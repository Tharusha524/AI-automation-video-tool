#include "VideoDecoder.h"

#include "FFmpegUtil.h"

#include <algorithm>
#include <cmath>

namespace mf {

struct VideoDecoder::Impl {
    ff::FormatPtr fmt;
    ff::CodecPtr codec;
    int stream = -1;
    AVRational tb{1, 1};
    int64_t startPts = 0;
    Rational fps;
    Flicks duration = 0;
    QSize display;
    AVRational sar{1, 1};

    ff::PacketPtr pkt;
    ff::FramePtr cur;   // last frame with pts <= requested time
    ff::FramePtr next;  // decoded look-ahead frame
    Flicks curPts = -1;
    Flicks nextPts = -1;
    bool haveCur = false;
    bool haveNext = false;
    bool eof = false;

    // Conversion cache
    ff::SwsPtr sws;
    int swsW = 0, swsH = 0, swsFmt = -1, swsDstW = 0, swsDstH = 0, swsCs = -1, swsRange = -1;
    QImage lastImage;
    Flicks lastImagePts = -1;
    QSize lastImageSize;

    Flicks toFlicks(int64_t pts) const
    {
        if (pts == AV_NOPTS_VALUE)
            return -1;
        return time::fromTimeBase(pts - startPts, tb.num, tb.den);
    }
    int64_t toStreamTs(Flicks t) const
    {
        const double sec = time::toSeconds(t);
        return startPts + int64_t(std::llround(sec * tb.den / double(tb.num)));
    }

    // Decodes one frame into `next`. Returns false at end of stream.
    bool decodeNext(int& decodedCounter)
    {
        while (true) {
            const int r = avcodec_receive_frame(codec.get(), next.get());
            if (r == 0) {
                nextPts = toFlicks(next->best_effort_timestamp != AV_NOPTS_VALUE ? next->best_effort_timestamp : next->pts);
                if (nextPts < 0)
                    nextPts = haveCur ? curPts + time::frameDuration(fps.isValid() ? fps : Rational{25, 1}) : 0;
                haveNext = true;
                ++decodedCounter;
                return true;
            }
            if (r == AVERROR_EOF) {
                eof = true;
                return false;
            }
            // Need more input.
            if (eof)
                return false;
            const int rr = av_read_frame(fmt.get(), pkt.get());
            if (rr < 0) {
                avcodec_send_packet(codec.get(), nullptr); // flush
                eof = true;
                // Drain remaining frames.
                const int r2 = avcodec_receive_frame(codec.get(), next.get());
                if (r2 == 0) {
                    nextPts = toFlicks(next->best_effort_timestamp);
                    if (nextPts < 0)
                        nextPts = haveCur ? curPts + time::frameDuration(fps) : 0;
                    haveNext = true;
                    ++decodedCounter;
                    return true;
                }
                return false;
            }
            if (pkt->stream_index == stream)
                avcodec_send_packet(codec.get(), pkt.get());
            av_packet_unref(pkt.get());
        }
    }

    void promote()
    {
        std::swap(cur, next);
        av_frame_unref(next.get());
        curPts = nextPts;
        haveCur = true;
        haveNext = false;
    }

    void seek(Flicks t)
    {
        av_seek_frame(fmt.get(), stream, toStreamTs(std::max<Flicks>(0, t)), AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codec.get());
        av_frame_unref(cur.get());
        av_frame_unref(next.get());
        haveCur = haveNext = false;
        eof = false;
    }

    QImage convert(const AVFrame* f, QSize maxSize)
    {
        int dispW = f->width;
        if (sar.num > 0 && sar.den > 0 && sar.num != sar.den)
            dispW = int(std::lround(double(f->width) * sar.num / sar.den));
        QSize dst = QSize(dispW, f->height).scaled(maxSize, Qt::KeepAspectRatio);
        if (dst.width() > dispW || dst.height() > f->height)
            dst = QSize(dispW, f->height);
        dst = dst.expandedTo(QSize(2, 2));
        if (!sws || swsW != f->width || swsH != f->height || swsFmt != f->format || swsDstW != dst.width() ||
            swsDstH != dst.height() || swsCs != f->colorspace || swsRange != f->color_range) {
            sws.reset(sws_getContext(f->width, f->height, AVPixelFormat(f->format), dst.width(), dst.height(),
                                     AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr));
            swsW = f->width;
            swsH = f->height;
            swsFmt = f->format;
            swsDstW = dst.width();
            swsDstH = dst.height();
            swsCs = f->colorspace;
            swsRange = f->color_range;
            ff::setYuvToRgbColours(sws.get(), f);
        }
        if (!sws)
            return {};
        QImage img(dst, QImage::Format_ARGB32);
        uint8_t* dstData[4] = {img.bits(), nullptr, nullptr, nullptr};
        int dstLines[4] = {int(img.bytesPerLine()), 0, 0, 0};
        sws_scale(sws.get(), f->data, f->linesize, 0, f->height, dstData, dstLines);
        return img;
    }
};

VideoDecoder::VideoDecoder() = default;
VideoDecoder::~VideoDecoder() = default;

bool VideoDecoder::isOpen() const { return d && d->codec; }
void VideoDecoder::close() { d.reset(); }
Rational VideoDecoder::frameRate() const { return d ? d->fps : Rational{}; }
Flicks VideoDecoder::duration() const { return d ? d->duration : 0; }
QSize VideoDecoder::displaySize() const { return d ? d->display : QSize(); }

bool VideoDecoder::open(const QString& path, int threads, QString* error)
{
    close();
    m_path = path;
    auto impl = std::make_unique<Impl>();
    QString err;
    impl->fmt = ff::openInput(path, &err);
    if (!impl->fmt) {
        if (error) *error = err;
        return false;
    }
    const AVCodec* dec = nullptr;
    impl->stream = av_find_best_stream(impl->fmt.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &dec, 0);
    if (impl->stream < 0 || !dec) {
        if (error) *error = QStringLiteral("No decodable video stream.");
        return false;
    }
    AVStream* st = impl->fmt->streams[impl->stream];
    impl->codec.reset(avcodec_alloc_context3(dec));
    avcodec_parameters_to_context(impl->codec.get(), st->codecpar);
    impl->codec->thread_count = std::max(1, threads);
    impl->codec->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    if (int e = avcodec_open2(impl->codec.get(), dec, nullptr); e < 0) {
        if (error) *error = QStringLiteral("Cannot open decoder: %1").arg(ff::errorString(e));
        return false;
    }
    impl->tb = st->time_base;
    impl->startPts = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    AVRational fr = st->avg_frame_rate.num > 0 ? st->avg_frame_rate : st->r_frame_rate;
    impl->fps = fr.num > 0 && fr.den > 0 ? time::normalizeFps(av_q2d(fr)) : Rational{25, 1};
    if (impl->fmt->duration > 0)
        impl->duration = time::fromTimeBase(impl->fmt->duration, 1, AV_TIME_BASE);
    impl->sar = st->codecpar->sample_aspect_ratio;
    int dispW = st->codecpar->width;
    if (impl->sar.num > 0 && impl->sar.den > 0)
        dispW = int(std::lround(double(dispW) * impl->sar.num / impl->sar.den));
    impl->display = QSize(dispW, st->codecpar->height);
    impl->pkt.reset(av_packet_alloc());
    impl->cur.reset(av_frame_alloc());
    impl->next.reset(av_frame_alloc());
    d = std::move(impl);
    return true;
}

void VideoDecoder::setKeyframesOnly(bool on)
{
    if (isOpen())
        d->codec->skip_frame = on ? AVDISCARD_NONKEY : AVDISCARD_DEFAULT;
}

QImage VideoDecoder::frameAt(Flicks t, QSize maxSize, Flicks* framePts)
{
    if (!isOpen())
        return {};
    Impl& s = *d;
    t = std::max<Flicks>(0, t);

    // Still on the current frame? (Known when the look-ahead frame is later
    // than t, or when the stream has ended.)
    const bool inCurrent = s.haveCur && s.curPts <= t && (s.haveNext ? t < s.nextPts : s.eof);
    if (!inCurrent) {
        // Forward within ~2 s of the current position: just decode on (no seek).
        const bool forward = s.haveCur && t > s.curPts && t - s.curPts < 2 * kFlicksPerSecond;
        if (!forward) {
            // Seek. If the demuxer lands after the target, back off and retry.
            Flicks backoff = 0;
            for (int attempt = 0; attempt < 4; ++attempt) {
                s.seek(t - backoff);
                ++m_seeks;
                if (!s.decodeNext(m_decoded))
                    break;
                if (s.nextPts <= t || t - backoff <= 0)
                    break;
                backoff = backoff == 0 ? kFlicksPerSecond : backoff * 3;
            }
            if (s.haveNext && !s.haveCur)
                s.promote(); // first frame after seek
        }
        // Decode forward until the look-ahead frame is past t.
        while (true) {
            if (!s.haveNext && !s.decodeNext(m_decoded))
                break; // end of stream: keep the last frame
            if (s.nextPts <= t)
                s.promote();
            else
                break;
        }
        if (!s.haveCur && s.haveNext)
            s.promote();
    }
    if (!s.haveCur)
        return {};
    if (framePts)
        *framePts = s.curPts;
    if (s.lastImagePts == s.curPts && s.lastImageSize == maxSize && !s.lastImage.isNull())
        return s.lastImage;
    AVRational sar = s.cur->sample_aspect_ratio.num > 0 ? s.cur->sample_aspect_ratio : s.sar;
    s.sar = sar;
    s.lastImage = s.convert(s.cur.get(), maxSize);
    s.lastImagePts = s.curPts;
    s.lastImageSize = maxSize;
    return s.lastImage;
}

} // namespace mf
