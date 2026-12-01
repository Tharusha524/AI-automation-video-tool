#include "Thumbnailer.h"

#include "FFmpegUtil.h"

#include <QFileInfo>
#include <QImageReader>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>

#include <algorithm>

namespace mf {

namespace {

QSize fitInside(QSize src, QSize box)
{
    if (src.isEmpty())
        return box;
    QSize s = src.scaled(box, Qt::KeepAspectRatio);
    // Never upscale.
    if (s.width() > src.width() || s.height() > src.height())
        s = src;
    return s.expandedTo(QSize(2, 2));
}

QImage frameToImage(const AVFrame* frame, QSize maxSize, AVRational sar)
{
    int dispW = frame->width;
    if (sar.num > 0 && sar.den > 0 && sar.num != sar.den)
        dispW = int(std::lround(double(frame->width) * sar.num / sar.den));
    const QSize dst = fitInside(QSize(dispW, frame->height), maxSize);

    ff::SwsPtr sws(sws_getContext(frame->width, frame->height, AVPixelFormat(frame->format), dst.width(),
                                  dst.height(), AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr));
    if (!sws)
        return {};
    QImage img(dst, QImage::Format_ARGB32);
    uint8_t* dstData[4] = {img.bits(), nullptr, nullptr, nullptr};
    int dstLinesize[4] = {int(img.bytesPerLine()), 0, 0, 0};
    sws_scale(sws.get(), frame->data, frame->linesize, 0, frame->height, dstData, dstLinesize);
    return img;
}

} // namespace

QImage decodeVideoFrame(const QString& path, Flicks at, QSize maxSize, QString* error)
{
    QString err;
    ff::FormatPtr fmt = ff::openInput(path, &err);
    if (!fmt) {
        if (error) *error = err;
        return {};
    }
    const AVCodec* codec = nullptr;
    const int vIdx = av_find_best_stream(fmt.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    if (vIdx < 0 || !codec) {
        if (error) *error = QStringLiteral("No decodable video stream.");
        return {};
    }
    AVStream* st = fmt->streams[vIdx];

    ff::CodecPtr ctx(avcodec_alloc_context3(codec));
    if (!ctx || avcodec_parameters_to_context(ctx.get(), st->codecpar) < 0) {
        if (error) *error = QStringLiteral("Cannot create decoder.");
        return {};
    }
    ctx->thread_count = 2; // thumbnails run in parallel; keep each light
    if (int e = avcodec_open2(ctx.get(), codec, nullptr); e < 0) {
        if (error) *error = QStringLiteral("Cannot open decoder: %1").arg(ff::errorString(e));
        return {};
    }

    // Target timestamp in stream units.
    const double seconds = time::toSeconds(std::max<Flicks>(0, at));
    int64_t target = av_rescale_q(int64_t(seconds * AV_TIME_BASE), AV_TIME_BASE_Q, st->time_base);
    if (st->start_time != AV_NOPTS_VALUE)
        target += st->start_time;
    if (seconds > 0.0) {
        if (av_seek_frame(fmt.get(), vIdx, target, AVSEEK_FLAG_BACKWARD) >= 0)
            avcodec_flush_buffers(ctx.get());
    }

    ff::PacketPtr pkt(av_packet_alloc());
    ff::FramePtr frame(av_frame_alloc());
    ff::FramePtr best(av_frame_alloc());
    bool haveBest = false;
    bool done = false;
    int decoded = 0;
    constexpr int kMaxFrames = 400; // bound the work for long GOPs

    auto drain = [&]() {
        while (!done) {
            const int e = avcodec_receive_frame(ctx.get(), frame.get());
            if (e < 0)
                break;
            ++decoded;
            av_frame_unref(best.get());
            av_frame_move_ref(best.get(), frame.get());
            haveBest = true;
            const int64_t ts = best->best_effort_timestamp;
            if (ts == AV_NOPTS_VALUE || ts >= target || decoded >= kMaxFrames)
                done = true;
        }
    };

    while (!done && av_read_frame(fmt.get(), pkt.get()) >= 0) {
        if (pkt->stream_index == vIdx) {
            if (avcodec_send_packet(ctx.get(), pkt.get()) >= 0)
                drain();
        }
        av_packet_unref(pkt.get());
    }
    if (!done) { // flush delayed frames at end of file
        avcodec_send_packet(ctx.get(), nullptr);
        drain();
    }
    if (!haveBest) {
        if (error) *error = QStringLiteral("No frame could be decoded.");
        return {};
    }
    AVRational sar = best->sample_aspect_ratio;
    if (sar.num <= 0)
        sar = st->codecpar->sample_aspect_ratio;
    QImage img = frameToImage(best.get(), maxSize, sar);
    if (img.isNull() && error)
        *error = QStringLiteral("Pixel format conversion failed.");
    return img;
}

QImage loadScaledImage(const QString& path, QSize maxSize, QString* error)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    QSize src = reader.size();
    if (src.isValid()) {
        if (reader.transformation() & QImageIOHandler::TransformationRotate90)
            src.transpose();
        const QSize dst = fitInside(src, maxSize);
        // Scaled reading lets JPEG decode at reduced size (much less memory).
        if (reader.transformation() & QImageIOHandler::TransformationRotate90)
            reader.setScaledSize(dst.transposed());
        else
            reader.setScaledSize(dst);
    }
    QImage img = reader.read();
    if (img.isNull()) {
        // Formats Qt cannot read (some WebP/TGA variants): fall back to FFmpeg.
        QString ffErr;
        img = decodeVideoFrame(path, 0, maxSize, &ffErr);
        if (img.isNull()) {
            if (error) *error = reader.errorString();
            return {};
        }
        return img;
    }
    if (img.width() > maxSize.width() || img.height() > maxSize.height())
        img = img.scaled(maxSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return img;
}

QImage renderSvg(const QString& path, QSize maxSize, QString* error)
{
    QSvgRenderer svg(path);
    if (!svg.isValid()) {
        if (error) *error = QStringLiteral("Invalid SVG.");
        return {};
    }
    QSize src = svg.defaultSize();
    if (src.isEmpty())
        src = QSize(512, 512);
    const QSize dst = src.scaled(maxSize, Qt::KeepAspectRatio).expandedTo(QSize(2, 2));
    QImage img(dst, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    svg.render(&p);
    return img;
}

QImage makeAudioTile(const MediaItem& item, QSize size)
{
    QImage img(size, QImage::Format_ARGB32_Premultiplied);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient g(0, 0, size.width(), size.height());
    g.setColorAt(0, QColor(0x1f, 0x3a, 0x4d));
    g.setColorAt(1, QColor(0x14, 0x1c, 0x2b));
    p.fillRect(img.rect(), g);

    // A plain music-note icon (drawn with shapes, no font needed). This is an
    // icon, not a waveform: real waveforms are computed in Phase 3.
    Q_UNUSED(item);
    const double u = std::min(size.width(), size.height()) / 10.0;
    const QPointF c(size.width() / 2.0, size.height() / 2.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x4f, 0xc3, 0xf7, 200));
    p.drawEllipse(QRectF(c.x() - 2.6 * u, c.y() + 0.9 * u, 2.2 * u, 1.6 * u));
    p.drawEllipse(QRectF(c.x() + 0.6 * u, c.y() + 0.3 * u, 2.2 * u, 1.6 * u));
    p.drawRect(QRectF(c.x() - 0.6 * u, c.y() - 2.8 * u, 0.4 * u, 4.5 * u));
    p.drawRect(QRectF(c.x() + 2.6 * u, c.y() - 3.4 * u, 0.4 * u, 4.5 * u));
    QPainterPath beam;
    beam.moveTo(c.x() - 0.6 * u, c.y() - 2.8 * u);
    beam.lineTo(c.x() + 3.0 * u, c.y() - 3.4 * u);
    beam.lineTo(c.x() + 3.0 * u, c.y() - 2.4 * u);
    beam.lineTo(c.x() - 0.6 * u, c.y() - 1.8 * u);
    beam.closeSubpath();
    p.drawPath(beam);
    return img;
}

QImage makePreviewImage(const MediaItem& item, QSize maxSize, QString* error)
{
    switch (item.type) {
    case MediaType::Video: {
        Flicks at = std::min<Flicks>(item.info.duration / 10, time::fromSeconds(5.0));
        return decodeVideoFrame(item.path, at, maxSize, error);
    }
    case MediaType::Image:
        return loadScaledImage(item.path, maxSize, error);
    case MediaType::Vector:
        return renderSvg(item.path, maxSize, error);
    case MediaType::Audio:
        return makeAudioTile(item, maxSize);
    case MediaType::Unknown:
        break;
    }
    if (error) *error = QStringLiteral("Unknown media type.");
    return {};
}

} // namespace mf
