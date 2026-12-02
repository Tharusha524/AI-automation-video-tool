#include "CodecSession.h"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
}

#include <algorithm>
#include <cmath>
#include <vector>

namespace mf::exp {

namespace {

template <class T>
std::vector<T> supported(const AVCodec* codec, AVCodecConfig what, T terminator)
{
    const void* raw = nullptr;
    int n = 0;
    std::vector<T> out;
    if (avcodec_get_supported_config(nullptr, codec, what, 0, &raw, &n) >= 0 && raw) {
        const T* list = static_cast<const T*>(raw);
        for (int i = 0; i < n && list[i] != terminator; ++i)
            out.push_back(list[i]);
    }
    return out; // empty = anything / unknown
}

AVPixelFormat choosePixelFormat(const AVCodec* codec, bool alpha, bool prores)
{
    const std::vector<AVPixelFormat> fmts = supported<AVPixelFormat>(codec, AV_CODEC_CONFIG_PIX_FORMAT, AV_PIX_FMT_NONE);
    std::vector<AVPixelFormat> prefs;
    if (alpha) // ProRes 4444 / VP9 (WebM marks alpha only for yuva420p)
        prefs = prores ? std::vector<AVPixelFormat>{AV_PIX_FMT_YUVA444P10LE} : std::vector<AVPixelFormat>{AV_PIX_FMT_YUVA420P};
    else if (prores)
        prefs = {AV_PIX_FMT_YUV422P10LE};
    else
        prefs = {AV_PIX_FMT_YUV420P, AV_PIX_FMT_NV12};
    for (AVPixelFormat p : prefs)
        if (fmts.empty() || std::find(fmts.begin(), fmts.end(), p) != fmts.end())
            return p;
    return fmts.empty() ? AV_PIX_FMT_YUV420P : fmts.front();
}

void setOpt(AVCodecContext* c, const char* key, const char* value)
{
    av_opt_set(c->priv_data, key, value, 0); // unknown options are ignored on purpose
}

} // namespace

QString audioEncoderFor(VideoCodec codec)
{
    switch (codec) {
    case VideoCodec::VP9:
        return avcodec_find_encoder_by_name("libopus") ? QStringLiteral("libopus") : QStringLiteral("opus");
    case VideoCodec::ProRes:
        return QStringLiteral("pcm_s16le");
    default:
        return QStringLiteral("aac");
    }
}

// ================================================================== video
bool VideoEncoder::open(const QString& encoderName, const VideoParams& p, bool globalHeader, QString* error)
{
    m_encoderFault = true;
    const AVCodec* codec = avcodec_find_encoder_by_name(encoderName.toLatin1().constData());
    if (!codec) {
        if (error) *error = QStringLiteral("Encoder %1 is not available in this FFmpeg build.").arg(encoderName);
        return false;
    }
    const EncoderInfo* info = encoderInfo(encoderName);
    m_hardware = info && info->hardware;
    if (info && (p.size.width() % info->sizeMultiple || p.size.height() % info->sizeMultiple)) {
        if (error)
            *error = QStringLiteral("%1 needs a width and height that are multiples of %2 (this video is %3×%4).")
                         .arg(info->label).arg(info->sizeMultiple).arg(p.size.width()).arg(p.size.height());
        return false;
    }
    if (p.alpha && info && !info->alpha) {
        if (error) *error = QStringLiteral("%1 cannot keep transparency.").arg(info->label);
        return false;
    }
    const bool prores = codec->id == AV_CODEC_ID_PRORES;
    m_ctx.reset(avcodec_alloc_context3(codec));
    AVCodecContext* c = m_ctx.get();
    c->width = p.size.width();
    c->height = p.size.height();
    c->time_base = AVRational{p.fps.den, p.fps.num};
    c->framerate = AVRational{p.fps.num, p.fps.den};
    c->sample_aspect_ratio = AVRational{1, 1};
    c->pix_fmt = choosePixelFormat(codec, p.alpha, prores);
    c->gop_size = std::max(1, int(std::lround(2.0 * p.fps.toDouble()))); // keyframe every 2 s
    c->color_primaries = AVCOL_PRI_BT709;
    c->color_trc = AVCOL_TRC_BT709;
    c->colorspace = AVCOL_SPC_BT709;
    c->color_range = AVCOL_RANGE_MPEG;
    if (!prores && p.bitrate > 0) {
        c->bit_rate = p.bitrate;
        if (encoderName != QLatin1String("libsvtav1")) { // SVT-AV1 accepts a cap only in CRF mode
            c->rc_max_rate = p.bitrate * 3 / 2;
            c->rc_buffer_size = int(std::min<qint64>(p.bitrate * 2, INT_MAX));
        }
    }
    if (!m_hardware)
        c->thread_count = 0; // automatic
    if (globalHeader)
        c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    // Speed-oriented settings per encoder (measured on the i5-1135G7).
    if (encoderName.endsWith(QLatin1String("_qsv"))) {
        setOpt(c, "preset", "faster");
    } else if (encoderName == QLatin1String("libsvtav1")) {
        setOpt(c, "preset", "10");
    } else if (encoderName == QLatin1String("libvpx-vp9")) {
        setOpt(c, "deadline", "realtime");
        setOpt(c, "cpu-used", "8");
        setOpt(c, "row-mt", "1");
        if (p.alpha)
            setOpt(c, "auto-alt-ref", "0");
    } else if (encoderName == QLatin1String("libkvazaar")) {
        setOpt(c, "kvazaar-params", "preset=veryfast");
    } else if (prores) {
        setOpt(c, "profile", p.alpha ? "4" : "3"); // 4444 / 422 HQ
        setOpt(c, "vendor", "apl0");
        if (p.alpha)
            setOpt(c, "alpha_bits", "16");
    }

    const int rc = avcodec_open2(c, codec, nullptr);
    if (rc < 0) {
        if (error) *error = QStringLiteral("%1 could not start: %2").arg(encoderName, ff::errorString(rc));
        m_ctx.reset();
        return false;
    }
    m_frame.reset(av_frame_alloc());
    m_frame->format = c->pix_fmt;
    m_frame->width = c->width;
    m_frame->height = c->height;
    if (av_frame_get_buffer(m_frame.get(), 0) < 0) {
        if (error) *error = QStringLiteral("Out of memory.");
        return false;
    }
    m_pkt.reset(av_packet_alloc());
    m_sws.reset(sws_getContext(c->width, c->height, AV_PIX_FMT_BGRA, c->width, c->height, c->pix_fmt,
                               SWS_BICUBIC | SWS_ACCURATE_RND, nullptr, nullptr, nullptr));
    if (!m_sws) {
        if (error) *error = QStringLiteral("Unsupported pixel format for %1.").arg(encoderName);
        return false;
    }
    // RGB (full range) -> BT.709 limited range YUV, matching the stream tags.
    sws_setColorspaceDetails(m_sws.get(), sws_getCoefficients(SWS_CS_ITU709), 1, sws_getCoefficients(SWS_CS_ITU709), 0,
                             0, 1 << 16, 1 << 16);
    m_encoderFault = false;
    return true;
}

bool VideoEncoder::drain(const PacketSink& sink, QString* error)
{
    for (;;) {
        const int rc = avcodec_receive_packet(m_ctx.get(), m_pkt.get());
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF)
            return true;
        if (rc < 0) {
            m_encoderFault = true;
            if (error) *error = QStringLiteral("The video encoder failed: %1").arg(ff::errorString(rc));
            return false;
        }
        const bool ok = sink(m_pkt.get());
        av_packet_unref(m_pkt.get());
        if (!ok) {
            if (error && error->isEmpty()) *error = QStringLiteral("Could not write to the output file.");
            return false;
        }
    }
}

bool VideoEncoder::encode(const QImage& image, int64_t pts, const PacketSink& sink, QString* error)
{
    if (av_frame_make_writable(m_frame.get()) < 0) {
        if (error) *error = QStringLiteral("Out of memory.");
        return false;
    }
    const uint8_t* src[4] = {image.constBits(), nullptr, nullptr, nullptr};
    const int srcStride[4] = {int(image.bytesPerLine()), 0, 0, 0};
    sws_scale(m_sws.get(), src, srcStride, 0, image.height(), m_frame->data, m_frame->linesize);
    m_frame->pts = pts;
    const int rc = avcodec_send_frame(m_ctx.get(), m_frame.get());
    if (rc < 0) {
        m_encoderFault = true;
        if (error) *error = QStringLiteral("The video encoder failed: %1").arg(ff::errorString(rc));
        return false;
    }
    return drain(sink, error);
}

bool VideoEncoder::flush(const PacketSink& sink, QString* error)
{
    const int rc = avcodec_send_frame(m_ctx.get(), nullptr);
    if (rc < 0 && rc != AVERROR_EOF) {
        m_encoderFault = true;
        if (error) *error = QStringLiteral("The video encoder failed: %1").arg(ff::errorString(rc));
        return false;
    }
    return drain(sink, error);
}

// ================================================================== audio
bool AudioEncoder::open(const QString& encoderName, int bitrate, bool globalHeader, QString* error)
{
    const AVCodec* codec = avcodec_find_encoder_by_name(encoderName.toLatin1().constData());
    if (!codec) {
        if (error) *error = QStringLiteral("Audio encoder %1 is not available.").arg(encoderName);
        return false;
    }
    m_ctx.reset(avcodec_alloc_context3(codec));
    AVCodecContext* c = m_ctx.get();
    const std::vector<AVSampleFormat> fmts =
        supported<AVSampleFormat>(codec, AV_CODEC_CONFIG_SAMPLE_FORMAT, AV_SAMPLE_FMT_NONE);
    c->sample_fmt = fmts.empty() ? AV_SAMPLE_FMT_FLTP : fmts.front();
    for (AVSampleFormat pref : {AV_SAMPLE_FMT_FLTP, AV_SAMPLE_FMT_FLT, AV_SAMPLE_FMT_S16, AV_SAMPLE_FMT_S16P})
        if (std::find(fmts.begin(), fmts.end(), pref) != fmts.end()) {
            c->sample_fmt = pref;
            break;
        }
    c->sample_rate = 48000;
    av_channel_layout_default(&c->ch_layout, 2);
    c->time_base = AVRational{1, 48000};
    if (codec->id != AV_CODEC_ID_PCM_S16LE)
        c->bit_rate = bitrate;
    if (codec->capabilities & AV_CODEC_CAP_EXPERIMENTAL)
        c->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;
    if (globalHeader)
        c->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
    const int rc = avcodec_open2(c, codec, nullptr);
    if (rc < 0) {
        if (error) *error = QStringLiteral("Audio encoder %1 could not start: %2").arg(encoderName, ff::errorString(rc));
        m_ctx.reset();
        return false;
    }
    const bool variable = codec->capabilities & AV_CODEC_CAP_VARIABLE_FRAME_SIZE;
    m_frameSize = c->frame_size > 0 && !variable ? c->frame_size : 1024;
    m_smallLast = variable || (codec->capabilities & AV_CODEC_CAP_SMALL_LAST_FRAME);
    m_frame.reset(av_frame_alloc());
    m_pkt.reset(av_packet_alloc());
    return true;
}

bool AudioEncoder::drain(const PacketSink& sink, QString* error)
{
    for (;;) {
        const int rc = avcodec_receive_packet(m_ctx.get(), m_pkt.get());
        if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF)
            return true;
        if (rc < 0) {
            if (error) *error = QStringLiteral("The audio encoder failed: %1").arg(ff::errorString(rc));
            return false;
        }
        const bool ok = sink(m_pkt.get());
        av_packet_unref(m_pkt.get());
        if (!ok) {
            if (error && error->isEmpty()) *error = QStringLiteral("Could not write to the output file.");
            return false;
        }
    }
}

bool AudioEncoder::encode(const float* in, int frames, int64_t pts, const PacketSink& sink, QString* error)
{
    AVCodecContext* c = m_ctx.get();
    av_frame_unref(m_frame.get());
    m_frame->format = c->sample_fmt;
    m_frame->sample_rate = 48000;
    m_frame->nb_samples = frames;
    av_channel_layout_copy(&m_frame->ch_layout, &c->ch_layout);
    if (av_frame_get_buffer(m_frame.get(), 0) < 0) {
        if (error) *error = QStringLiteral("Out of memory.");
        return false;
    }
    auto s16 = [](float v) { return int16_t(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f)); };
    switch (c->sample_fmt) {
    case AV_SAMPLE_FMT_FLTP:
        for (int ch = 0; ch < 2; ++ch) {
            float* d = reinterpret_cast<float*>(m_frame->data[ch]);
            for (int i = 0; i < frames; ++i)
                d[i] = in[2 * i + ch];
        }
        break;
    case AV_SAMPLE_FMT_FLT:
        std::copy(in, in + 2 * frames, reinterpret_cast<float*>(m_frame->data[0]));
        break;
    case AV_SAMPLE_FMT_S16P:
        for (int ch = 0; ch < 2; ++ch) {
            int16_t* d = reinterpret_cast<int16_t*>(m_frame->data[ch]);
            for (int i = 0; i < frames; ++i)
                d[i] = s16(in[2 * i + ch]);
        }
        break;
    default: { // S16 interleaved
        int16_t* d = reinterpret_cast<int16_t*>(m_frame->data[0]);
        for (int i = 0; i < 2 * frames; ++i)
            d[i] = s16(in[i]);
    }
    }
    m_frame->pts = pts;
    const int rc = avcodec_send_frame(c, m_frame.get());
    if (rc < 0) {
        if (error) *error = QStringLiteral("The audio encoder failed: %1").arg(ff::errorString(rc));
        return false;
    }
    return drain(sink, error);
}

bool AudioEncoder::flush(const PacketSink& sink, QString* error)
{
    avcodec_send_frame(m_ctx.get(), nullptr);
    return drain(sink, error);
}

} // namespace mf::exp
