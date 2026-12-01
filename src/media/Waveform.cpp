#include "Waveform.h"

#include "AudioDecoder.h"
#include "ThumbnailCache.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>

#include <algorithm>

namespace mf {

namespace {
constexpr quint32 kMagic = 0x4D465746; // "MFWF"
constexpr quint32 kVersion = 1;
} // namespace

std::shared_ptr<WaveformData> computeWaveform(const QString& path, const std::atomic<bool>* cancel)
{
    AudioDecoder dec;
    if (!dec.open(path))
        return nullptr;
    auto w = std::make_shared<WaveformData>();
    constexpr int samplesPerPeak = kAudioRate / WaveformData::kPeaksPerSecond; // 240
    constexpr int chunkPeaks = 200;                                            // 1 s per read
    std::vector<float> buf(size_t(samplesPerPeak) * chunkPeaks * kAudioChannels);
    const int64_t total = flicksToSamples(dec.duration());
    const int64_t limit = total > 0 ? total + kAudioRate : int64_t(kAudioRate) * 3600 * 6; // safety cap: 6 h
    w->peaks.reserve(size_t(std::max<int64_t>(1, total / samplesPerPeak)) * 2);
    for (int64_t pos = 0; pos < limit; pos += int64_t(samplesPerPeak) * chunkPeaks) {
        if (cancel && cancel->load())
            return nullptr;
        dec.read(pos, samplesPerPeak * chunkPeaks, buf.data());
        bool any = false;
        for (int p = 0; p < chunkPeaks; ++p) {
            float lo = 0.f, hi = 0.f;
            const float* s = buf.data() + size_t(p) * samplesPerPeak * kAudioChannels;
            for (int i = 0; i < samplesPerPeak; ++i) {
                const float v = 0.5f * (s[2 * i] + s[2 * i + 1]);
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            any = any || lo != 0.f || hi != 0.f;
            w->peaks.push_back(lo);
            w->peaks.push_back(hi);
        }
        if (total > 0 && pos + int64_t(samplesPerPeak) * chunkPeaks >= total)
            break;
        if (total <= 0 && !any)
            break; // unknown length: stop at the first fully silent second after the end
    }
    // Trim to the real duration.
    if (total > 0) {
        const size_t want = size_t((total + samplesPerPeak - 1) / samplesPerPeak) * 2;
        if (w->peaks.size() > want)
            w->peaks.resize(want);
    }
    return w;
}

bool saveWaveform(const WaveformData& w, const QString& file)
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const quint32 header[3] = {kMagic, kVersion, quint32(w.peaks.size())};
    f.write(reinterpret_cast<const char*>(header), sizeof(header));
    f.write(reinterpret_cast<const char*>(w.peaks.data()), qint64(w.peaks.size() * sizeof(float)));
    return f.commit();
}

std::shared_ptr<WaveformData> loadWaveform(const QString& file)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return nullptr;
    quint32 header[3] = {};
    if (f.read(reinterpret_cast<char*>(header), sizeof(header)) != sizeof(header) || header[0] != kMagic ||
        header[1] != kVersion || header[2] > 50'000'000)
        return nullptr;
    auto w = std::make_shared<WaveformData>();
    w->peaks.resize(header[2]);
    const qint64 bytes = qint64(w->peaks.size() * sizeof(float));
    if (f.read(reinterpret_cast<char*>(w->peaks.data()), bytes) != bytes)
        return nullptr;
    return w;
}

WaveformCache::WaveformCache(const QString& cacheDir, QObject* parent)
    : QObject(parent), m_dir(QDir(cacheDir).filePath(QStringLiteral("waveforms"))), m_pool(new QThreadPool(this))
{
    QDir().mkpath(m_dir);
    m_pool->setMaxThreadCount(1); // background only; never competes with playback
    m_pool->setThreadPriority(QThread::LowPriority);
}

WaveformCache::~WaveformCache()
{
    m_cancel = true;
    m_pool->clear();
    m_pool->waitForDone();
}

QString WaveformCache::filePathFor(const MediaItem& item) const
{
    return QDir(m_dir).filePath(ThumbnailCache::keyFor(item) + QStringLiteral(".wfm"));
}

std::shared_ptr<const WaveformData> WaveformCache::get(const MediaItem& item)
{
    if (!item.info.hasAudio || item.missing)
        return nullptr;
    const QString key = ThumbnailCache::keyFor(item);
    {
        QMutexLocker lock(&m_mutex);
        if (auto it = m_memory.constFind(key); it != m_memory.constEnd())
            return it.value();
        if (m_pending.contains(key))
            return nullptr;
        m_pending.insert(key);
    }
    QPointer<WaveformCache> self(this);
    const QString file = filePathFor(item);
    m_pool->start([self, item, key, file, cancel = &m_cancel] {
        std::shared_ptr<WaveformData> w = loadWaveform(file);
        if (!w) {
            w = computeWaveform(item.path, cancel);
            if (w)
                saveWaveform(*w, file);
        }
        if (!self)
            return;
        {
            QMutexLocker lock(&self->m_mutex);
            self->m_pending.remove(key);
            if (w)
                self->m_memory.insert(key, w);
        }
        QMetaObject::invokeMethod(self, [self, id = item.id] {
            if (self)
                emit self->ready(id);
        }, Qt::QueuedConnection);
    });
    return nullptr;
}

} // namespace mf
