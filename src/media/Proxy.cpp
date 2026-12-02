#include "Proxy.h"

#include "FFmpegUtil.h"
#include "ThumbnailCache.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QThreadPool>

#include <cmath>

namespace mf {

namespace {
struct OutputCloser {
    void operator()(AVFormatContext* c) const
    {
        if (!c)
            return;
        if (c->pb && !(c->oformat->flags & AVFMT_NOFILE))
            avio_closep(&c->pb);
        avformat_free_context(c);
    }
};
} // namespace

bool proxyRecommended(const MediaItem& item)
{
    if (item.type != MediaType::Video)
        return false;
    const QString codec = item.info.videoCodec.toLower();
    const bool heavyCodec = codec == QLatin1String("hevc") || codec == QLatin1String("prores") ||
                            codec == QLatin1String("av1") || codec == QLatin1String("vp9");
    const bool highBitDepth = item.info.pixelFormat.contains(QLatin1String("10")) ||
                              item.info.pixelFormat.contains(QLatin1String("12"));
    return item.info.height > 1080 || item.info.width > 1920 || heavyCodec || highBitDepth;
}

ProxyResult generateProxy(const QString& source, const QString& target, int height, const std::atomic<bool>* cancel,
                          const std::function<void(double)>& progress)
{
    ProxyResult res;
    QString err;
    ff::FormatPtr in = ff::openInput(source, &err);
    if (!in) {
        res.error = err;
        return res;
    }
    const AVCodec* dec = nullptr;
    const int vIdx = av_find_best_stream(in.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &dec, 0);
    if (vIdx < 0 || !dec) {
        res.error = QStringLiteral("No video stream.");
        return res;
    }
    AVStream* ist = in->streams[vIdx];
    ff::CodecPtr dctx(avcodec_alloc_context3(dec));
    avcodec_parameters_to_context(dctx.get(), ist->codecpar);
    dctx->thread_count = 2; // background job: leave CPU for the editor
    if (avcodec_open2(dctx.get(), dec, nullptr) < 0) {
        res.error = QStringLiteral("Cannot open decoder.");
        return res;
    }

    // Output size: `height` lines, display aspect preserved, even dimensions.
    AVRational sar = ist->codecpar->sample_aspect_ratio;
    double dispW = ist->codecpar->width;
    if (sar.num > 0 && sar.den > 0)
        dispW = dispW * sar.num / sar.den;
    const int outH = std::min(height, ist->codecpar->height) & ~1;
    const int outW = std::max(2, int(std::lround(dispW * outH / ist->codecpar->height)) & ~1);

    const QString tmp = target + QStringLiteral(".part");
    QDir().mkpath(QFileInfo(target).absolutePath());
    AVFormatContext* rawOut = nullptr;
    if (avformat_alloc_output_context2(&rawOut, nullptr, "matroska", tmp.toUtf8().constData()) < 0) {
        res.error = QStringLiteral("Cannot create output.");
        return res;
    }
    std::unique_ptr<AVFormatContext, OutputCloser> out(rawOut);

    const AVCodec* enc = avcodec_find_encoder(AV_CODEC_ID_MJPEG);
    ff::CodecPtr ectx(avcodec_alloc_context3(enc));
    ectx->width = outW;
    ectx->height = outH;
    ectx->pix_fmt = AV_PIX_FMT_YUVJ420P;
    ectx->time_base = ist->time_base;
    ectx->framerate = ist->avg_frame_rate;
    ectx->flags |= AV_CODEC_FLAG_QSCALE;
    ectx->global_quality = FF_QP2LAMBDA * 4; // good visual quality for editing
    ectx->thread_count = 2;
    // Keep the source's YUV matrix (the scaler doesn't convert it) and tag it,
    // so the proxy decodes to the same colours as the original.
    ectx->colorspace = ff::effectiveColorspace(dctx->colorspace, dctx->height);
    ectx->color_range = AVCOL_RANGE_JPEG;
    if (out->oformat->flags & AVFMT_GLOBALHEADER)
        ectx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    if (avcodec_open2(ectx.get(), enc, nullptr) < 0) {
        res.error = QStringLiteral("Cannot open MJPEG encoder.");
        return res;
    }
    AVStream* ost = avformat_new_stream(out.get(), nullptr);
    avcodec_parameters_from_context(ost->codecpar, ectx.get());
    ost->time_base = ectx->time_base;
    ost->avg_frame_rate = ist->avg_frame_rate;
    if (!(out->oformat->flags & AVFMT_NOFILE) &&
        avio_open(&out->pb, tmp.toUtf8().constData(), AVIO_FLAG_WRITE) < 0) {
        res.error = QStringLiteral("Cannot write %1").arg(tmp);
        return res;
    }
    if (avformat_write_header(out.get(), nullptr) < 0) {
        res.error = QStringLiteral("Cannot write proxy header.");
        return res;
    }

    ff::SwsPtr sws;
    ff::PacketPtr pkt(av_packet_alloc());
    ff::PacketPtr opkt(av_packet_alloc());
    ff::FramePtr frame(av_frame_alloc());
    ff::FramePtr scaled(av_frame_alloc());
    scaled->format = AV_PIX_FMT_YUVJ420P;
    scaled->width = outW;
    scaled->height = outH;
    av_frame_get_buffer(scaled.get(), 0);

    const int64_t start = ist->start_time != AV_NOPTS_VALUE ? ist->start_time : 0;
    const double totalSec = in->duration > 0 ? double(in->duration) / AV_TIME_BASE : 0.0;

    auto writePackets = [&]() -> bool {
        while (avcodec_receive_packet(ectx.get(), opkt.get()) == 0) {
            opkt->stream_index = ost->index;
            av_packet_rescale_ts(opkt.get(), ectx->time_base, ost->time_base);
            if (av_interleaved_write_frame(out.get(), opkt.get()) < 0)
                return false;
        }
        return true;
    };
    auto encodeFrame = [&](AVFrame* f) -> bool {
        if (!sws)
            sws.reset(sws_getContext(f->width, f->height, AVPixelFormat(f->format), outW, outH, AV_PIX_FMT_YUVJ420P,
                                     SWS_BICUBIC, nullptr, nullptr, nullptr));
        av_frame_make_writable(scaled.get());
        sws_scale(sws.get(), f->data, f->linesize, 0, f->height, scaled->data, scaled->linesize);
        const int64_t pts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
        // Keep the source timeline but start at zero, like the decoder does.
        scaled->pts = pts == AV_NOPTS_VALUE ? res.frames : pts - start;
        ++res.frames;
        if (progress && totalSec > 0 && res.frames % 15 == 0)
            progress(std::clamp(double(scaled->pts) * av_q2d(ist->time_base) / totalSec, 0.0, 1.0));
        return avcodec_send_frame(ectx.get(), scaled.get()) >= 0 && writePackets();
    };

    bool ok = true;
    while (ok && av_read_frame(in.get(), pkt.get()) >= 0) {
        if (cancel && cancel->load()) {
            ok = false;
            res.error = QStringLiteral("Canceled.");
        } else if (pkt->stream_index == vIdx && avcodec_send_packet(dctx.get(), pkt.get()) >= 0) {
            while (ok && avcodec_receive_frame(dctx.get(), frame.get()) == 0) {
                ok = encodeFrame(frame.get());
                av_frame_unref(frame.get());
            }
        }
        av_packet_unref(pkt.get());
    }
    if (ok) { // flush decoder and encoder
        avcodec_send_packet(dctx.get(), nullptr);
        while (ok && avcodec_receive_frame(dctx.get(), frame.get()) == 0) {
            ok = encodeFrame(frame.get());
            av_frame_unref(frame.get());
        }
        avcodec_send_frame(ectx.get(), nullptr);
        ok = ok && writePackets();
        ok = ok && av_write_trailer(out.get()) >= 0;
        if (!ok && res.error.isEmpty())
            res.error = QStringLiteral("Encoding failed.");
    }
    out.reset(); // close file before renaming
    if (!ok || res.frames == 0) {
        QFile::remove(tmp);
        if (res.error.isEmpty())
            res.error = QStringLiteral("No frames decoded.");
        return res;
    }
    QFile::remove(target);
    if (!QFile::rename(tmp, target)) {
        QFile::remove(tmp);
        res.error = QStringLiteral("Cannot finalize proxy file.");
        return res;
    }
    if (progress)
        progress(1.0);
    res.ok = true;
    return res;
}

// ---------------------------------------------------------------- manager
ProxyManager::ProxyManager(const QString& proxyDir, QObject* parent)
    : QObject(parent), m_dir(proxyDir), m_pool(new QThreadPool(this))
{
    QDir().mkpath(m_dir);
    m_pool->setMaxThreadCount(1); // one proxy at a time, in the background
    m_pool->setThreadPriority(QThread::LowestPriority);
}

ProxyManager::~ProxyManager()
{
    cancelAll();
    m_pool->waitForDone();
}

QString ProxyManager::proxyPathFor(const MediaItem& item) const
{
    return QDir(m_dir).filePath(ThumbnailCache::keyFor(item) + QStringLiteral("_540p.mkv"));
}

bool ProxyManager::hasProxy(const MediaItem& item) const
{
    return item.type == MediaType::Video && QFileInfo::exists(proxyPathFor(item));
}

void ProxyManager::request(const MediaItem& item)
{
    if (item.type != MediaType::Video || item.missing || hasProxy(item) || m_queued.contains(item.id))
        return;
    m_queued.insert(item.id);
    m_cancel = false;
    QPointer<ProxyManager> self(this);
    const QString target = proxyPathFor(item);
    m_pool->start([self, item, target, cancel = &m_cancel] {
        const ProxyResult r = generateProxy(item.path, target, kProxyHeight, cancel, [&](double f) {
            QMetaObject::invokeMethod(self, [self, id = item.id, f] {
                if (self)
                    emit self->progress(id, f);
            }, Qt::QueuedConnection);
        });
        if (r.ok)
            qInfo() << "Proxy created:" << target << r.frames << "frames";
        else
            qWarning() << "Proxy failed for" << item.path << ":" << r.error;
        QMetaObject::invokeMethod(self, [self, id = item.id, ok = r.ok, e = r.error] {
            if (!self)
                return;
            self->m_queued.remove(id);
            emit self->finished(id, ok, e);
        }, Qt::QueuedConnection);
    });
}

bool ProxyManager::remove(const MediaItem& item)
{
    return QFile::remove(proxyPathFor(item));
}

void ProxyManager::cancelAll()
{
    m_cancel = true;
    m_pool->clear();
}

} // namespace mf
