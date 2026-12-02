#include "Encoders.h"

#include "CodecSession.h"

#include <QElapsedTimer>
#include <QPainter>
#include <QRandomGenerator>

#include <cmath>

namespace mf {

const QVector<EncoderInfo>& knownEncoders()
{
    static const QVector<EncoderInfo> list = {
        {"h264_qsv", VideoCodec::H264, true, "Intel Quick Sync (hardware)"},
        {"libopenh264", VideoCodec::H264, false, "OpenH264 (software)"},
        {"hevc_qsv", VideoCodec::HEVC, true, "Intel Quick Sync (hardware)"},
        {"libkvazaar", VideoCodec::HEVC, false, "Kvazaar (software)", false, 8},
        {"av1_qsv", VideoCodec::AV1, true, "Intel Quick Sync (hardware, 12th gen+)"},
        {"libsvtav1", VideoCodec::AV1, false, "SVT-AV1 (software)"},
        {"vp9_qsv", VideoCodec::VP9, true, "Intel Quick Sync (hardware)"},
        {"libvpx-vp9", VideoCodec::VP9, false, "libvpx (software)", true},
        {"prores_ks", VideoCodec::ProRes, false, "ProRes (software)", true},
    };
    return list;
}

QVector<EncoderInfo> availableEncoders(VideoCodec codec)
{
    QVector<EncoderInfo> out;
    for (const EncoderInfo& e : knownEncoders())
        if (e.codec == codec && avcodec_find_encoder_by_name(e.name.toLatin1().constData()))
            out.push_back(e);
    return out;
}

const EncoderInfo* encoderInfo(const QString& name)
{
    for (const EncoderInfo& e : knownEncoders())
        if (e.name == name)
            return &e;
    return nullptr;
}

QString codecDisplayName(VideoCodec codec)
{
    switch (codec) {
    case VideoCodec::H264: return QStringLiteral("H.264");
    case VideoCodec::HEVC: return QStringLiteral("H.265 / HEVC");
    case VideoCodec::AV1: return QStringLiteral("AV1");
    case VideoCodec::VP9: return QStringLiteral("VP9");
    case VideoCodec::ProRes: return QStringLiteral("ProRes");
    }
    return {};
}

QString containerFormat(VideoCodec codec)
{
    switch (codec) {
    case VideoCodec::VP9: return QStringLiteral("webm");
    case VideoCodec::ProRes: return QStringLiteral("mov");
    default: return QStringLiteral("mp4");
    }
}

QString fileExtension(VideoCodec codec) { return containerFormat(codec); }

bool codecSupportsAlpha(VideoCodec codec) { return codec == VideoCodec::ProRes || codec == VideoCodec::VP9; }

QString codecKey(VideoCodec codec)
{
    switch (codec) {
    case VideoCodec::H264: return QStringLiteral("h264");
    case VideoCodec::HEVC: return QStringLiteral("hevc");
    case VideoCodec::AV1: return QStringLiteral("av1");
    case VideoCodec::VP9: return QStringLiteral("vp9");
    case VideoCodec::ProRes: return QStringLiteral("prores");
    }
    return {};
}

VideoCodec codecFromKey(const QString& key, bool* ok)
{
    for (VideoCodec c : {VideoCodec::H264, VideoCodec::HEVC, VideoCodec::AV1, VideoCodec::VP9, VideoCodec::ProRes})
        if (codecKey(c) == key) {
            if (ok) *ok = true;
            return c;
        }
    if (ok) *ok = false;
    return VideoCodec::H264;
}

EncoderBenchmark benchmarkEncoder(const QString& name, QSize size, int frames)
{
    EncoderBenchmark r;
    r.encoder = name;
    exp::VideoEncoder enc;
    exp::VideoParams p;
    p.size = size;
    p.fps = {30, 1};
    p.bitrate = suggestedBitrate(encoderInfo(name) ? encoderInfo(name)->codec : VideoCodec::H264, size, p.fps, 2);
    if (!enc.open(name, p, false, &r.error))
        return r;
    // A few realistic frames (gradient, moving shapes, grain), cycled.
    QVector<QImage> images;
    QRandomGenerator rng(7);
    for (int i = 0; i < 6; ++i) {
        QImage img(size, QImage::Format_ARGB32_Premultiplied);
        QPainter g(&img);
        QLinearGradient grad(0, 0, size.width(), size.height());
        grad.setColorAt(0, QColor::fromHsv((i * 40) % 360, 180, 200));
        grad.setColorAt(1, QColor::fromHsv((i * 40 + 160) % 360, 200, 90));
        g.fillRect(img.rect(), grad);
        g.setBrush(Qt::white);
        g.drawEllipse(QPointF(size.width() * (0.2 + 0.1 * i), size.height() / 2.0), size.height() / 6.0, size.height() / 6.0);
        g.end();
        uchar* bits = img.bits();
        for (qsizetype k = 0; k < img.sizeInBytes(); k += 4 * 7)
            bits[k] = uchar(std::clamp(int(bits[k]) + int(rng.bounded(24)) - 12, 0, 255));
        images.push_back(img);
    }
    qint64 packets = 0;
    const exp::PacketSink sink = [&](AVPacket*) {
        ++packets;
        return true;
    };
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < frames; ++i)
        if (!enc.encode(images[i % images.size()], i, sink, &r.error))
            return r;
    if (!enc.flush(sink, &r.error))
        return r;
    const double sec = std::max(1e-3, t.elapsed() / 1000.0);
    if (packets == 0) {
        r.error = QStringLiteral("%1 produced no output.").arg(name);
        return r;
    }
    r.ok = true;
    r.fps = frames / sec;
    return r;
}

QStringList encoderOrder(VideoCodec codec, const QHash<QString, double>& bench)
{
    QVector<EncoderInfo> list = availableEncoders(codec);
    // Measured working (fastest first), then unmeasured (default order), then failed.
    auto rank = [&](const EncoderInfo& e) {
        if (!bench.contains(e.name))
            return 1;
        return bench.value(e.name) > 0 ? 0 : 2;
    };
    std::stable_sort(list.begin(), list.end(), [&](const EncoderInfo& a, const EncoderInfo& b) {
        const int ra = rank(a), rb = rank(b);
        if (ra != rb)
            return ra < rb;
        if (ra == 0)
            return bench.value(a.name) > bench.value(b.name);
        return false;
    });
    QStringList out;
    for (const EncoderInfo& e : list)
        out << e.name;
    return out;
}

qint64 suggestedBitrate(VideoCodec codec, QSize size, Rational fps, int quality)
{
    // Bits per pixel per frame for H.264 (YouTube recommends ~8 Mbit/s for 1080p30).
    static const double bpp[] = {0.045, 0.08, 0.13};
    double b = double(size.width()) * size.height() * std::max(1.0, fps.toDouble()) * bpp[std::clamp(quality, 0, 2)];
    if (codec == VideoCodec::HEVC || codec == VideoCodec::AV1 || codec == VideoCodec::VP9)
        b *= 0.6; // newer codecs need less for the same quality
    if (codec == VideoCodec::ProRes)
        b = double(size.width()) * size.height() * std::max(1.0, fps.toDouble()) * 3.5; // ~220 Mbit/s at 1080p30 (HQ)
    return std::max<qint64>(200000, qint64(b));
}

} // namespace mf
