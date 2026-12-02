#include "PlaybackEngine.h"

#include "AudioDecoder.h"
#include "AudioMixer.h"
#include "Compositor.h"

#include <QThread>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace mf {

namespace {
constexpr size_t kQueueMax = 6;           // frames rendered ahead
constexpr int kAudioChunk = 1024;         // frames per mix call (~21 ms)
constexpr Flicks kOutputLatency = kFlicksPerSecond / 50; // ~20 ms device latency
} // namespace

PlaybackEngine::PlaybackEngine(QObject* parent) : PlaybackEngine(Options{}, parent) {}

PlaybackEngine::PlaybackEngine(const Options& options, QObject* parent)
    : QObject(parent), m_opt(options), m_cache(512 * 1024) // KB; replaced by setCacheLimit
{
    qRegisterMetaType<mf::Flicks>("mf::Flicks");
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(4);
    connect(&m_timer, &QTimer::timeout, this, &PlaybackEngine::tick);
    m_renderThread = std::thread([this] { renderLoop(); });
}

PlaybackEngine::~PlaybackEngine()
{
    m_timer.stop();
    stopPlayback();
    {
        std::lock_guard lk(m_mutex);
        m_quit = true;
    }
    m_cv.notify_all();
    if (m_renderThread.joinable())
        m_renderThread.join();
}

Rational PlaybackEngine::fps() const
{
    return m_uiCtx && m_uiCtx->fps.isValid() ? m_uiCtx->fps : Rational{30, 1};
}

Flicks PlaybackEngine::duration() const
{
    return m_uiCtx ? m_uiCtx->timeline.duration : 0;
}

QSize PlaybackEngine::outputSize(const RenderContext& ctx, double scale) const
{
    const int w = std::max(2, int(ctx.canvas.width() * scale) & ~1);
    const int h = std::max(2, int(ctx.canvas.height() * scale) & ~1);
    return {w, h};
}

void PlaybackEngine::setCacheLimit(qint64 bytes)
{
    std::lock_guard lk(m_mutex);
    m_cache.setMaxCost(int(std::max<qint64>(16 * 1024, bytes / 1024)));
}

PlaybackEngine::Stats PlaybackEngine::stats() const
{
    Stats s;
    s.displayedFrames = m_displayed;
    s.droppedFrames = m_dropped;
    s.audioActive = m_audioActive;
    s.audioUnderruns = m_output.underruns();
    std::lock_guard lk(m_mutex);
    s.cachedFrames = int(m_cache.count());
    s.cacheBytes = qint64(m_cache.totalCost()) * 1024;
    s.renderMsAvg = m_renderCount ? m_renderMsTotal / m_renderCount : 0.0;
    return s;
}

// ======================================================= context changes
void PlaybackEngine::setContext(RenderContextPtr ctx)
{
    const bool wasPlaying = m_playing;
    if (wasPlaying)
        stopPlayback();
    m_uiCtx = std::move(ctx);
    {
        std::lock_guard lk(m_mutex);
        m_ctx = m_uiCtx;
        m_cache.clear(); // timeline or media changed: cached frames are stale
        m_queue.clear();
    }
    ++m_generation;
    m_position = std::min(m_position, duration());
    if (wasPlaying && duration() > 0)
        startPlayback();
    else
        seek(m_position);
}

void PlaybackEngine::setPreviewScale(double scale)
{
    if (qFuzzyCompare(scale, m_uiScale))
        return;
    const bool wasPlaying = m_playing;
    if (wasPlaying)
        stopPlayback();
    m_uiScale = scale;
    {
        std::lock_guard lk(m_mutex);
        m_scale = scale;
        m_cache.clear();
        m_queue.clear();
    }
    ++m_generation;
    if (wasPlaying)
        startPlayback();
    else
        seek(m_position);
}

// ============================================================ transport
void PlaybackEngine::seek(Flicks t)
{
    t = std::clamp<Flicks>(t, 0, std::max<Flicks>(0, duration()));
    if (m_playing) {
        stopPlayback();
        m_position = t;
        startPlayback();
        emit positionChanged(t);
        return;
    }
    m_position = t;
    ++m_generation;
    {
        std::lock_guard lk(m_mutex);
        m_seekPending = true;
        m_seekTarget = t;
    }
    m_cv.notify_all();
    emit positionChanged(t);
}

void PlaybackEngine::stepFrames(int frames)
{
    if (m_playing)
        pause();
    const std::int64_t f = time::flicksToFrame(m_position, fps()) + frames;
    seek(time::frameToFlicks(std::max<std::int64_t>(0, f), fps()));
}

void PlaybackEngine::play()
{
    if (m_playing || !m_uiCtx || duration() <= 0)
        return;
    if (m_position >= duration() - time::frameDuration(fps()))
        m_position = 0; // at the end: start over
    startPlayback();
    emit playingChanged(true);
}

void PlaybackEngine::pause()
{
    if (!m_playing)
        return;
    const Flicks t = std::min(clockNow(), duration());
    stopPlayback();
    m_position = t;
    emit playingChanged(false);
    seek(t); // show the exact paused frame
}

void PlaybackEngine::togglePlay()
{
    m_playing ? pause() : play();
}

void PlaybackEngine::startPlayback()
{
    m_playStart = m_position;
    m_lastShown = -1;
    ++m_generation;
    const std::int64_t first = time::flicksToFrame(m_position, fps());
    m_displayFrame = first;
    {
        std::lock_guard lk(m_mutex);
        m_queue.clear();
        m_seekPending = false;
        m_renderPlaying = true;
        m_nextFrame = first;
    }
    m_cv.notify_all();

    m_audioActive = false;
    if (m_opt.audio) {
        {
            std::lock_guard lk(m_audioCtxMutex);
            m_audioCtx = m_uiCtx;
        }
        m_ring.clear();
        m_audioNextSample = flicksToSamples(m_position);
        m_audioRun = true;
        m_audioThread = std::thread([this] { audioLoop(); });
        // No waiting here (it would freeze the UI while audio files open):
        // the audio clock only advances once real audio arrives.
        QString err;
        m_audioActive = m_output.start(&m_ring, m_opt.nullAudioDevice, &err);
        if (!m_audioActive)
            qWarning() << "Audio output unavailable, playing without sound:" << err;
        m_audioConsumedAtStart = m_output.framesConsumed();
    }
    m_wall.start();
    m_playing = true;
    m_timer.start();
}

void PlaybackEngine::stopPlayback()
{
    m_timer.stop();
    m_output.stop();
    m_audioActive = false;
    if (m_audioThread.joinable()) {
        m_audioRun = false;
        m_audioThread.join();
    }
    {
        std::lock_guard lk(m_mutex);
        m_renderPlaying = false;
        m_queue.clear();
    }
    ++m_generation;
    m_playing = false;
}

Flicks PlaybackEngine::clockNow() const
{
    if (!m_playing)
        return m_position;
    if (m_audioActive) {
        const std::int64_t consumed = m_output.framesConsumed() - m_audioConsumedAtStart;
        // Device callbacks arrive every ~10 ms; interpolate in between so the
        // picture moves smoothly (capped at one callback period).
        if (consumed <= 0)
            return m_playStart; // audio still starting: hold the first frame
        const std::int64_t sinceNs =
            std::clamp<std::int64_t>(AudioOutput::nowNs() - m_output.lastCallbackNs(), 0, 12'000'000);
        const Flicks since = Flicks(double(sinceNs) * (double(kFlicksPerSecond) / 1e9));
        const Flicks t = m_playStart + samplesToFlicks(consumed) + since - kOutputLatency;
        return std::max(m_playStart, t);
    }
    return m_playStart + Flicks(double(m_wall.nsecsElapsed()) * (double(kFlicksPerSecond) / 1e9));
}

void PlaybackEngine::tick()
{
    const Flicks end = duration();
    Flicks t = clockNow();
    if (t >= end) {
        t = end;
        stopPlayback();
        m_position = end;
        emit playingChanged(false);
        emit positionChanged(end);
        seek(std::max<Flicks>(0, end - time::frameDuration(fps())));
        return;
    }
    m_position = t;
    const Rational r = fps();
    const std::int64_t target = time::flicksToFrame(t, r);
    m_displayFrame = target;

    QImage show;
    std::int64_t shownIndex = -1;
    {
        std::lock_guard lk(m_mutex);
        // Frames that are already due: show the newest of them (a little
        // late beats not at all); older ones are dropped.
        while (!m_queue.empty() && m_queue.front().index <= target) {
            if (shownIndex > m_lastShown)
                ++m_dropped; // superseded by a newer due frame
            show = m_queue.front().image;
            shownIndex = m_queue.front().index;
            m_queue.pop_front();
        }
        if (shownIndex <= m_lastShown)
            shownIndex = -1;
    }
    m_cv.notify_all(); // queue has room again
    if (shownIndex >= 0) {
        m_lastShown = shownIndex;
        ++m_displayed;
        emit frameReady(show, time::frameToFlicks(shownIndex, r));
    }
    const qint64 now = m_wall.elapsed();
    if (now - m_lastPositionSignal >= 33) {
        m_lastPositionSignal = now;
        emit positionChanged(t);
    }
}

// ========================================================= render thread
void PlaybackEngine::renderLoop()
{
    Compositor compositor(m_opt.decoderThreads);
    std::unique_lock lk(m_mutex);
    while (true) {
        m_cv.wait(lk, [this] {
            return m_quit || m_seekPending || (m_renderPlaying && m_queue.size() < kQueueMax && m_ctx);
        });
        if (m_quit)
            break;
        const RenderContextPtr ctx = m_ctx;
        if (!ctx) {
            m_seekPending = false;
            continue;
        }
        const double scale = m_scale;
        const quint64 gen = m_generation.load();
        const Rational fr = ctx->fps.isValid() ? ctx->fps : Rational{30, 1};
        bool isSeek = false;
        std::int64_t index;
        if (m_seekPending) {
            isSeek = true;
            m_seekPending = false;
            index = time::flicksToFrame(m_seekTarget, fr);
        } else {
            // Skip ahead if playback has overtaken the renderer. When a frame
            // takes longer to render than to show, render the frame that will
            // be due once it is finished (otherwise every frame arrives late
            // and is dropped).
            const double frameMs = 1000.0 / std::max(1.0, fr.toDouble());
            const std::int64_t lead =
                m_renderMsRecent > frameMs ? std::int64_t(std::ceil(m_renderMsRecent / frameMs)) : 0;
            index = std::max(m_nextFrame, m_displayFrame.load() + lead);
            m_nextFrame = index + 1;
        }
        QImage img;
        if (const QImage* cached = m_cache.object(index))
            img = *cached;
        lk.unlock();

        if (img.isNull()) {
            QElapsedTimer t;
            t.start();
            img = compositor.render(*ctx, time::frameToFlicks(index, fr), outputSize(*ctx, scale));
            const double ms = t.nsecsElapsed() / 1e6;
            lk.lock();
            m_renderMsTotal += ms;
            ++m_renderCount;
            m_renderMsRecent = m_renderMsRecent <= 0 ? ms : m_renderMsRecent * 0.8 + ms * 0.2;
            if (m_ctx == ctx && qFuzzyCompare(m_scale, scale))
                m_cache.insert(index, new QImage(img), int(std::max<qsizetype>(1, img.sizeInBytes() / 1024)));
        } else {
            lk.lock();
        }

        if (gen != m_generation.load())
            continue; // superseded while rendering
        if (isSeek) {
            const Flicks at = time::frameToFlicks(index, fr);
            QMetaObject::invokeMethod(this, [this, img, at, gen] {
                if (gen == m_generation.load() && !m_playing)
                    emit frameReady(img, at);
            }, Qt::QueuedConnection);
        } else if (m_renderPlaying) {
            m_queue.push_back({index, img});
        }
    }
    lk.unlock();
    compositor.releaseResources();
}

// ========================================================== audio thread
void PlaybackEngine::audioLoop()
{
    AudioMixer mixer;
    std::vector<float> buf(size_t(kAudioChunk) * kAudioChannels);
    while (m_audioRun.load()) {
        if (m_ring.freeSpace() < kAudioChunk) {
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
            continue;
        }
        RenderContextPtr ctx;
        {
            std::lock_guard lk(m_audioCtxMutex);
            ctx = m_audioCtx;
        }
        if (!ctx)
            break;
        const std::int64_t pos = m_audioNextSample.load();
        mixer.mix(*ctx, pos, kAudioChunk, buf.data());
        m_ring.write(buf.data(), kAudioChunk);
        m_audioNextSample = pos + kAudioChunk;
    }
}

} // namespace mf
