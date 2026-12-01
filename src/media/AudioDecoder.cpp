#include "AudioDecoder.h"

#include "FFmpegUtil.h"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>

namespace mf {

namespace {
struct SwrFreer { void operator()(SwrContext* s) const { swr_free(&s); } };
} // namespace

struct AudioDecoder::Impl {
    ff::FormatPtr fmt;
    ff::CodecPtr codec;
    std::unique_ptr<SwrContext, SwrFreer> swr;
    ff::PacketPtr pkt;
    ff::FramePtr frame;
    int stream = -1;
    AVRational tb{1, 1};
    int64_t startPts = 0;
    Flicks duration = 0;

    // Decoded, resampled samples: fifo[0] is sample position fifoStart.
    std::vector<float> fifo;
    int64_t fifoStart = 0;
    int64_t decodePos = -1; // sample position of the next decoded sample (-1 = unknown)
    bool eof = false;

    int64_t fifoEnd() const { return fifoStart + int64_t(fifo.size() / kAudioChannels); }

    bool decodeMore()
    {
        while (true) {
            int r = avcodec_receive_frame(codec.get(), frame.get());
            if (r == 0) {
                if (decodePos < 0) {
                    const int64_t pts = frame->best_effort_timestamp != AV_NOPTS_VALUE ? frame->best_effort_timestamp : 0;
                    decodePos = flicksToSamples(time::fromTimeBase(pts - startPts, tb.num, tb.den));
                    // The FIFO restarts at the first decoded position after a seek.
                    fifo.clear();
                    fifoStart = decodePos;
                }
                const int outMax = swr_get_out_samples(swr.get(), frame->nb_samples) + 32;
                const size_t old = fifo.size();
                fifo.resize(old + size_t(outMax) * kAudioChannels);
                uint8_t* outPtr = reinterpret_cast<uint8_t*>(fifo.data() + old);
                const int got = swr_convert(swr.get(), &outPtr, outMax, const_cast<const uint8_t**>(frame->extended_data),
                                            frame->nb_samples);
                fifo.resize(old + size_t(std::max(0, got)) * kAudioChannels);
                decodePos += std::max(0, got);
                av_frame_unref(frame.get());
                return true;
            }
            if (r == AVERROR_EOF || eof) {
                eof = true;
                return false;
            }
            if (av_read_frame(fmt.get(), pkt.get()) < 0) {
                avcodec_send_packet(codec.get(), nullptr);
                eof = true;
                continue; // drain
            }
            if (pkt->stream_index == stream)
                avcodec_send_packet(codec.get(), pkt.get());
            av_packet_unref(pkt.get());
        }
    }

    void seek(int64_t samplePos)
    {
        const double sec = double(std::max<int64_t>(0, samplePos)) / kAudioRate;
        const int64_t ts = startPts + int64_t(std::llround(sec * tb.den / double(tb.num)));
        av_seek_frame(fmt.get(), stream, ts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codec.get());
        swr_init(swr.get()); // drop resampler history
        fifo.clear();
        decodePos = -1;
        eof = false;
    }
};

AudioDecoder::AudioDecoder() = default;
AudioDecoder::~AudioDecoder() = default;

bool AudioDecoder::isOpen() const { return d && d->codec; }
Flicks AudioDecoder::duration() const { return d ? d->duration : 0; }

bool AudioDecoder::open(const QString& path, QString* error)
{
    d.reset();
    auto s = std::make_unique<Impl>();
    QString err;
    s->fmt = ff::openInput(path, &err);
    if (!s->fmt) {
        if (error) *error = err;
        return false;
    }
    const AVCodec* dec = nullptr;
    s->stream = av_find_best_stream(s->fmt.get(), AVMEDIA_TYPE_AUDIO, -1, -1, &dec, 0);
    if (s->stream < 0 || !dec) {
        if (error) *error = QStringLiteral("No audio stream.");
        return false;
    }
    AVStream* st = s->fmt->streams[s->stream];
    s->codec.reset(avcodec_alloc_context3(dec));
    avcodec_parameters_to_context(s->codec.get(), st->codecpar);
    if (int e = avcodec_open2(s->codec.get(), dec, nullptr); e < 0) {
        if (error) *error = QStringLiteral("Cannot open audio decoder: %1").arg(ff::errorString(e));
        return false;
    }
    if (s->codec->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC)
        av_channel_layout_default(&s->codec->ch_layout, std::max(1, s->codec->ch_layout.nb_channels));

    AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
    SwrContext* swr = nullptr;
    if (swr_alloc_set_opts2(&swr, &stereo, AV_SAMPLE_FMT_FLT, kAudioRate, &s->codec->ch_layout, s->codec->sample_fmt,
                            s->codec->sample_rate, 0, nullptr) < 0 ||
        swr_init(swr) < 0) {
        swr_free(&swr);
        if (error) *error = QStringLiteral("Cannot create resampler.");
        return false;
    }
    s->swr.reset(swr);
    s->tb = st->time_base;
    s->startPts = st->start_time != AV_NOPTS_VALUE ? st->start_time : 0;
    if (s->fmt->duration > 0)
        s->duration = time::fromTimeBase(s->fmt->duration, 1, AV_TIME_BASE);
    s->pkt.reset(av_packet_alloc());
    s->frame.reset(av_frame_alloc());
    d = std::move(s);
    return true;
}

void AudioDecoder::read(std::int64_t start, int frames, float* out)
{
    std::fill(out, out + size_t(frames) * kAudioChannels, 0.0f);
    if (!isOpen() || frames <= 0)
        return;
    Impl& s = *d;
    const int64_t end = start + frames;

    // Reposition when the request is outside what sequential decoding covers.
    const bool covered = s.decodePos >= 0 && start >= s.fifoStart && start <= s.fifoEnd() + kAudioRate / 2;
    if (!covered) {
        s.seek(start);
        ++m_seeks;
    }
    bool backedOff = covered;
    while (s.fifoEnd() < end && !s.eof) {
        if (!s.decodeMore())
            break;
        // Seek landed well after the request (inexact seeking): back off once.
        // If the stream itself starts later, the gap is simply silence.
        if (!backedOff && s.fifoStart - start > kAudioRate / 10 && start > 0) {
            backedOff = true;
            s.seek(std::max<int64_t>(0, start - kAudioRate));
            ++m_seeks;
        }
    }

    // Copy the overlap [max(start, fifoStart), min(end, fifoEnd)).
    const int64_t from = std::max(start, s.fifoStart);
    const int64_t to = std::min(end, s.fifoEnd());
    if (to > from) {
        const size_t srcOff = size_t(from - s.fifoStart) * kAudioChannels;
        const size_t dstOff = size_t(from - start) * kAudioChannels;
        std::memcpy(out + dstOff, s.fifo.data() + srcOff, size_t(to - from) * kAudioChannels * sizeof(float));
    }

    // Drop consumed samples, keeping a little history for small rewinds.
    const int64_t keepFrom = std::max(s.fifoStart, start - kAudioRate / 10);
    if (keepFrom > s.fifoStart) {
        const size_t n = size_t(keepFrom - s.fifoStart) * kAudioChannels;
        s.fifo.erase(s.fifo.begin(), s.fifo.begin() + std::min(n, s.fifo.size()));
        s.fifoStart = keepFrom;
    }
}

} // namespace mf
