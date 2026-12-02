#include "Exporter.h"

#include "AudioDecoder.h"
#include "AudioMixer.h"
#include "CodecSession.h"
#include "Compositor.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>
#include <QTemporaryFile>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace mf {

namespace {

struct OutputCloser {
    void operator()(AVFormatContext* c) const
    {
        if (c->pb)
            avio_closep(&c->pb);
        avformat_free_context(c);
    }
};
using OutputPtr = std::unique_ptr<AVFormatContext, OutputCloser>;

// Bounded hand-off between the render thread and the encoder thread.
class FrameQueue {
public:
    explicit FrameQueue(size_t capacity) : m_cap(capacity) {}
    bool push(QImage img) // false if the queue was aborted
    {
        std::unique_lock lk(m_m);
        m_cv.wait(lk, [&] { return m_items.size() < m_cap || m_aborted; });
        if (m_aborted)
            return false;
        m_items.push_back(std::move(img));
        m_cv.notify_all();
        return true;
    }
    bool pop(QImage& out) // false when closed and empty, or aborted
    {
        std::unique_lock lk(m_m);
        m_cv.wait(lk, [&] { return !m_items.empty() || m_closed || m_aborted; });
        if (m_aborted || m_items.empty())
            return false;
        out = std::move(m_items.front());
        m_items.pop_front();
        m_cv.notify_all();
        return true;
    }
    void close()
    {
        std::lock_guard lk(m_m);
        m_closed = true;
        m_cv.notify_all();
    }
    void abort()
    {
        std::lock_guard lk(m_m);
        m_aborted = true;
        m_items.clear();
        m_cv.notify_all();
    }

private:
    std::mutex m_m;
    std::condition_variable m_cv;
    std::deque<QImage> m_items;
    size_t m_cap;
    bool m_closed = false;
    bool m_aborted = false;
};

QString sizeText(qint64 bytes)
{
    if (bytes >= qint64(1) << 30)
        return QStringLiteral("%1 GB").arg(double(bytes) / (1 << 30), 0, 'f', 1);
    return QStringLiteral("%1 MB").arg(double(bytes) / (1 << 20), 0, 'f', 0);
}

int missingMediaUsed(const RenderContext& ctx)
{
    QSet<QString> used;
    for (const Track& t : ctx.timeline.tracks)
        for (const Clip& c : t.clips)
            if (!c.mediaId.isEmpty())
                used.insert(c.mediaId);
    int n = 0;
    for (const QString& id : used) {
        const auto it = ctx.media.constFind(id);
        if (it != ctx.media.cend() && it->missing)
            ++n;
    }
    return n;
}

QString uniquePath(const QString& path)
{
    const QFileInfo fi(path);
    for (int n = 2;; ++n) {
        const QString p = fi.dir().filePath(QStringLiteral("%1 (%2).%3").arg(fi.completeBaseName()).arg(n).arg(fi.suffix()));
        if (!QFileInfo::exists(p))
            return p;
    }
}

// One attempt with one encoder.
ExportResult runOnce(const RenderContext& ctxIn, const ExportSettings& s, const QString& encoderName,
                     const ProgressFn& progress, const std::atomic<bool>* cancel, bool* encoderFault)
{
    ExportResult r;
    r.encoder = encoderName;
    r.path = s.outputPath;
    *encoderFault = false;

    RenderContext ctx = ctxIn; // full quality: original media, more motion-blur samples
    ctx.useProxies = false;
    ctx.motionBlurSamples = std::max(1, s.motionBlurSamples);
    const QSize size = exportSize(ctx, s);
    Flicks start = 0, end = 0;
    const int total = exportFrameCount(ctx, s, &start, &end);
    const Rational fps = ctx.fps.isValid() ? ctx.fps : Rational{30, 1};

    const QString part = s.outputPath + QStringLiteral(".part");
    QFile::remove(part);
    auto failWith = [&](const QString& e) {
        r.error = e;
        return r;
    };

    AVFormatContext* raw = nullptr;
    const QByteArray fmt = containerFormat(s.codec).toLatin1();
    if (avformat_alloc_output_context2(&raw, nullptr, fmt.constData(), part.toUtf8().constData()) < 0 || !raw)
        return failWith(QStringLiteral("Cannot create a %1 file.").arg(QString::fromLatin1(fmt)));
    OutputPtr oc(raw);
    const bool globalHeader = raw->oformat->flags & AVFMT_GLOBALHEADER;

    // ---- video
    exp::VideoEncoder venc;
    exp::VideoParams vp;
    vp.size = size;
    vp.fps = fps;
    vp.bitrate = s.videoBitrate > 0 ? s.videoBitrate : suggestedBitrate(s.codec, size, fps, s.quality);
    vp.alpha = s.transparent;
    QString err;
    if (!venc.open(encoderName, vp, globalHeader, &err)) {
        *encoderFault = true;
        return failWith(err);
    }
    AVStream* vs = avformat_new_stream(raw, nullptr);
    avcodec_parameters_from_context(vs->codecpar, venc.context());
    vs->time_base = venc.context()->time_base;
    vs->avg_frame_rate = venc.context()->framerate;
    if (s.codec == VideoCodec::HEVC)
        vs->codecpar->codec_tag = MKTAG('h', 'v', 'c', '1'); // plays on Apple devices / browsers too

    // ---- audio
    exp::AudioEncoder aenc;
    AVStream* as = nullptr;
    if (s.audio) {
        if (!aenc.open(exp::audioEncoderFor(s.codec), s.audioBitrate, globalHeader, &err))
            return failWith(err);
        as = avformat_new_stream(raw, nullptr);
        avcodec_parameters_from_context(as->codecpar, aenc.context());
        as->time_base = aenc.context()->time_base;
    }

    // ---- file
    int rc = avio_open(&raw->pb, part.toUtf8().constData(), AVIO_FLAG_WRITE);
    if (rc < 0)
        return failWith(QStringLiteral("Cannot create %1: %2").arg(QDir::toNativeSeparators(part), ff::errorString(rc)));
    AVDictionary* opts = nullptr;
    if (s.codec != VideoCodec::VP9)
        av_dict_set(&opts, "movflags", "+faststart", 0); // index at the start: plays while downloading
    rc = avformat_write_header(raw, &opts);
    av_dict_free(&opts);
    if (rc < 0) {
        oc.reset();
        QFile::remove(part);
        return failWith(QStringLiteral("Cannot write the file header: %1").arg(ff::errorString(rc)));
    }

    QString writeError;
    auto writePacket = [&](AVPacket* p, AVRational from, AVStream* st) {
        av_packet_rescale_ts(p, from, st->time_base);
        p->stream_index = st->index;
        const int w = av_interleaved_write_frame(raw, p);
        if (w < 0 && writeError.isEmpty())
            writeError = w == AVERROR(ENOSPC) ? QStringLiteral("The disk is full.")
                                              : QStringLiteral("Could not write the file: %1").arg(ff::errorString(w));
        return w >= 0;
    };
    const exp::PacketSink vsink = [&](AVPacket* p) { return writePacket(p, venc.context()->time_base, vs); };
    const exp::PacketSink asink = [&](AVPacket* p) { return writePacket(p, aenc.context()->time_base, as); };

    // ---- encoder thread: video frames in order, audio mixed up to each frame's end
    FrameQueue queue(3);
    std::atomic<bool> failed{false};
    std::atomic<int> written{0};
    QString threadError;
    bool threadEncoderFault = false;
    std::thread worker([&] {
        AudioMixer mixer;
        const int64_t a0 = flicksToSamples(start);
        const int64_t aTotal = flicksToSamples(end) - a0;
        int64_t aDone = 0;
        const int fs = s.audio ? aenc.frameSize() : 0;
        std::vector<float> buf(size_t(2 * std::max(fs, 1)), 0.0f);
        auto pumpAudio = [&](int64_t upTo) {
            while (s.audio && aDone < upTo) {
                const int n = int(std::min<int64_t>(fs, upTo - aDone));
                if (n < fs && upTo < aTotal)
                    break; // only full encoder frames until the very end
                std::fill(buf.begin(), buf.end(), 0.0f);
                mixer.mix(ctx, a0 + aDone, n, buf.data());
                const int encN = n < fs && !aenc.smallLastFrame() ? fs : n;
                if (!aenc.encode(buf.data(), encN, aDone, asink, &threadError))
                    return false;
                aDone += n;
            }
            return true;
        };
        QImage img;
        int64_t i = 0;
        bool ok = true;
        while (ok && queue.pop(img)) {
            if (!venc.encode(img, i, vsink, &threadError)) {
                threadEncoderFault = venc.encoderFault();
                ok = false;
                break;
            }
            ++i;
            written = int(i);
            const int64_t upTo = std::min(aTotal, flicksToSamples(start + time::frameToFlicks(i, fps)) - a0);
            ok = pumpAudio(upTo);
        }
        if (ok && i == total) {
            ok = venc.flush(vsink, &threadError);
            if (!ok)
                threadEncoderFault = venc.encoderFault();
            ok = ok && pumpAudio(aTotal) && (!s.audio || aenc.flush(asink, &threadError));
        } else if (ok) {
            ok = false; // stopped early (cancel / render problem)
        }
        if (!ok) {
            failed = true;
            queue.abort();
        }
    });

    // ---- render loop (this thread)
    Compositor compositor(2, 8);
    QElapsedTimer timer;
    timer.start();
    qint64 lastReport = -1000;
    for (int f = 0; f < total; ++f) {
        if (cancel && cancel->load()) {
            r.cancelled = true;
            break;
        }
        if (failed)
            break;
        QImage img = compositor.render(ctx, start + time::frameToFlicks(f, fps), size, s.transparent);
        if (s.transparent)
            img = img.convertToFormat(QImage::Format_ARGB32); // straight alpha for the encoder
        if (!queue.push(std::move(img)))
            break;
        const qint64 now = timer.elapsed();
        if (progress && (now - lastReport >= 100 || f + 1 == total)) {
            lastReport = now;
            ExportProgress pr;
            pr.totalFrames = total;
            pr.frame = written;
            if (pr.frame >= 3 && now > 0) {
                pr.fps = pr.frame * 1000.0 / now;
                pr.etaSeconds = (total - pr.frame) / pr.fps;
            }
            progress(pr);
        }
    }
    if (r.cancelled)
        queue.abort();
    else
        queue.close();
    worker.join();
    compositor.releaseResources();

    const bool good = !r.cancelled && !failed && written == total;
    if (good) {
        rc = av_write_trailer(raw);
        if (rc < 0 && writeError.isEmpty())
            writeError = QStringLiteral("Could not finish the file: %1").arg(ff::errorString(rc));
    }
    oc.reset(); // closes the file
    if (!good || !writeError.isEmpty()) {
        QFile::remove(part);
        if (r.cancelled)
            return r;
        *encoderFault = threadEncoderFault && writeError.isEmpty();
        return failWith(!writeError.isEmpty() ? writeError
                        : !threadError.isEmpty() ? threadError
                                                 : QStringLiteral("Rendering stopped unexpectedly."));
    }

    // ---- finish: replace the target only now that the file is complete
    QString target = s.outputPath;
    if (QFileInfo::exists(target) && !QFile::remove(target)) {
        target = uniquePath(target);
        r.warnings << QStringLiteral("%1 is in use (open in a player?), so the video was saved as %2.")
                          .arg(QFileInfo(s.outputPath).fileName(), QFileInfo(target).fileName());
    }
    if (!QFile::rename(part, target)) {
        QFile::remove(part);
        return failWith(QStringLiteral("Could not save %1.").arg(QDir::toNativeSeparators(target)));
    }
    r.ok = true;
    r.path = target;
    r.frames = total;
    r.bytes = QFileInfo(target).size();
    if (progress) {
        ExportProgress pr;
        pr.frame = pr.totalFrames = total;
        pr.etaSeconds = 0;
        progress(pr);
    }
    return r;
}

} // namespace

QSize exportSize(const RenderContext& ctx, const ExportSettings& s)
{
    QSize size = s.size.isEmpty() ? ctx.canvas : s.size;
    // 4:2:0 video needs even dimensions.
    return QSize(std::max(2, size.width() & ~1), std::max(2, size.height() & ~1));
}

int exportFrameCount(const RenderContext& ctx, const ExportSettings& s, Flicks* startOut, Flicks* endOut)
{
    const Flicks dur = ctx.timeline.duration;
    const Flicks start = std::clamp<Flicks>(s.start, 0, dur);
    const Flicks end = s.end < 0 ? dur : std::clamp<Flicks>(s.end, start, dur);
    if (startOut) *startOut = start;
    if (endOut) *endOut = end;
    const Flicks fd = time::frameDuration(ctx.fps.isValid() ? ctx.fps : Rational{30, 1});
    return int((end - start + fd - 1) / fd);
}

qint64 estimateExportBytes(const RenderContext& ctx, const ExportSettings& s)
{
    Flicks start = 0, end = 0;
    exportFrameCount(ctx, s, &start, &end);
    const double sec = time::toSeconds(end - start);
    const QSize size = exportSize(ctx, s);
    double bps = double(s.videoBitrate > 0 ? s.videoBitrate : suggestedBitrate(s.codec, size, ctx.fps, s.quality));
    if (s.codec == VideoCodec::ProRes && s.transparent)
        bps *= 1.5; // 4444
    if (s.audio)
        bps += s.codec == VideoCodec::ProRes ? 1536000 : s.audioBitrate;
    return qint64(bps / 8.0 * sec * 1.05) + 64 * 1024;
}

QString exportProblem(const RenderContext& ctx, const ExportSettings& s)
{
    if (exportFrameCount(ctx, s) <= 0)
        return QStringLiteral("The timeline is empty, so there is nothing to export.");
    if (s.outputPath.trimmed().isEmpty())
        return QStringLiteral("Choose a file name.");
    if (s.transparent && !codecSupportsAlpha(s.codec))
        return QStringLiteral("A transparent background needs ProRes 4444 (.mov) or VP9 (.webm).");
    const QFileInfo fi(s.outputPath);
    const QDir dir = fi.absoluteDir();
    if (!dir.exists())
        return QStringLiteral("The folder %1 does not exist.").arg(QDir::toNativeSeparators(dir.absolutePath()));
    {
        QTemporaryFile probe(dir.filePath(QStringLiteral(".mf_write_test_XXXXXX")));
        if (!probe.open())
            return QStringLiteral("Cannot write to the folder %1.").arg(QDir::toNativeSeparators(dir.absolutePath()));
    }
    const QStorageInfo disk(dir.absolutePath());
    const qint64 need = estimateExportBytes(ctx, s) + 50LL * 1024 * 1024;
    if (disk.isValid() && disk.bytesAvailable() >= 0 && disk.bytesAvailable() < need)
        return QStringLiteral("Not enough free space on %1: about %2 needed, %3 free.")
            .arg(disk.rootPath(), sizeText(need), sizeText(disk.bytesAvailable()));
    return {};
}

ExportResult exportVideo(const RenderContext& ctx, const ExportSettings& s, const QHash<QString, double>& bench,
                         const ProgressFn& progress, const std::atomic<bool>* cancel)
{
    QElapsedTimer timer;
    timer.start();
    ExportResult r;
    r.path = s.outputPath;
    if (const QString problem = exportProblem(ctx, s); !problem.isEmpty()) {
        r.error = problem;
        return r;
    }
    QStringList candidates = encoderOrder(s.codec, bench);
    if (!s.encoder.isEmpty()) {
        candidates.removeAll(s.encoder);
        candidates.prepend(s.encoder);
    }
    if (s.transparent) // only encoders that keep the alpha channel
        candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                        [](const QString& n) { return !encoderInfo(n) || !encoderInfo(n)->alpha; }),
                         candidates.end());
    if (candidates.isEmpty()) {
        r.error = QStringLiteral("No %1 encoder is available.").arg(codecDisplayName(s.codec));
        return r;
    }
    QStringList warnings;
    if (const int missing = missingMediaUsed(ctx))
        warnings << QStringLiteral("%1 media file(s) are missing and will not appear in the video.").arg(missing);
    for (int i = 0; i < candidates.size(); ++i) {
        bool fault = false;
        r = runOnce(ctx, s, candidates[i], progress, cancel, &fault);
        if (r.ok || r.cancelled || !fault || i + 1 == candidates.size())
            break;
        const EncoderInfo* next = encoderInfo(candidates[i + 1]);
        warnings << QStringLiteral("%1 failed (%2). Used %3 instead.")
                        .arg(encoderInfo(candidates[i]) ? encoderInfo(candidates[i])->label : candidates[i], r.error,
                             next ? next->label : candidates[i + 1]);
    }
    r.warnings = warnings + r.warnings;
    r.seconds = timer.elapsed() / 1000.0;
    return r;
}

} // namespace mf
