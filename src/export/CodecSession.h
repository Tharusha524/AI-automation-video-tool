#pragma once
// Internal helpers for the exporter and the encoder benchmark: thin wrappers
// around FFmpeg encoders that take QImage frames / float audio.

#include "Encoders.h"
#include "FFmpegUtil.h"

#include <QImage>

#include <functional>

namespace mf::exp {

using PacketSink = std::function<bool(AVPacket*)>; // returns false on write errors

struct VideoParams {
    QSize size;
    Rational fps{30, 1};
    qint64 bitrate = 0;   // ignored by ProRes
    bool alpha = false;   // keep transparency (ProRes 4444 / VP9)
};

class VideoEncoder {
public:
    // globalHeader: the muxer wants codec headers out of band (MP4/MOV/WebM).
    bool open(const QString& encoderName, const VideoParams& p, bool globalHeader, QString* error);
    AVCodecContext* context() const { return m_ctx.get(); }
    bool isHardware() const { return m_hardware; }
    // image: p.size; ARGB32 (straight alpha) or ARGB32_Premultiplied when opaque.
    bool encode(const QImage& image, int64_t pts, const PacketSink& sink, QString* error);
    bool flush(const PacketSink& sink, QString* error);
    // True when the last failure came from the encoder itself (not the sink):
    // the export can be retried with another encoder.
    bool encoderFault() const { return m_encoderFault; }

private:
    bool drain(const PacketSink& sink, QString* error);
    ff::CodecPtr m_ctx;
    ff::FramePtr m_frame;
    ff::PacketPtr m_pkt;
    ff::SwsPtr m_sws;
    bool m_hardware = false;
    bool m_encoderFault = false;
};

class AudioEncoder {
public:
    bool open(const QString& encoderName, int bitrate, bool globalHeader, QString* error);
    AVCodecContext* context() const { return m_ctx.get(); }
    int frameSize() const { return m_frameSize; } // samples per encoder frame
    // interleaved stereo float at 48 kHz; frames <= frameSize().
    bool encode(const float* interleaved, int frames, int64_t pts, const PacketSink& sink, QString* error);
    bool flush(const PacketSink& sink, QString* error);
    bool smallLastFrame() const { return m_smallLast; }

private:
    bool drain(const PacketSink& sink, QString* error);
    ff::CodecPtr m_ctx;
    ff::FramePtr m_frame;
    ff::PacketPtr m_pkt;
    int m_frameSize = 1024;
    bool m_smallLast = true;
};

// Audio encoder used with each container.
QString audioEncoderFor(VideoCodec codec);

} // namespace mf::exp
