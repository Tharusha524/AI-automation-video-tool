#pragma once
// Video/audio encoders available for export, and a quick speed test used to
// pick the fastest working encoder on this PC (Quick Sync is not assumed to
// be fastest: with the current Intel driver it is slower than software).

#include "Flicks.h"

#include <QHash>
#include <QSize>
#include <QStringList>
#include <QVector>

namespace mf {

enum class VideoCodec { H264, HEVC, AV1, VP9, ProRes };

struct EncoderInfo {
    QString name;      // FFmpeg encoder name
    VideoCodec codec;
    bool hardware = false;
    QString label;     // for the UI
    bool alpha = false;      // can keep transparency
    int sizeMultiple = 2;    // width/height must be multiples of this
};

// Every encoder we know how to drive, in default preference order.
const QVector<EncoderInfo>& knownEncoders();
// Known encoders for `codec` that exist in the loaded FFmpeg build.
QVector<EncoderInfo> availableEncoders(VideoCodec codec);
const EncoderInfo* encoderInfo(const QString& name);

QString codecDisplayName(VideoCodec codec);
QString containerFormat(VideoCodec codec); // FFmpeg muxer name: "mp4", "webm", "mov"
QString fileExtension(VideoCodec codec);   // "mp4", "webm", "mov"
bool codecSupportsAlpha(VideoCodec codec); // ProRes 4444, VP9
QString codecKey(VideoCodec codec);        // stable id for settings: "h264", "hevc"...
VideoCodec codecFromKey(const QString& key, bool* ok = nullptr);

struct EncoderBenchmark {
    QString encoder;
    bool ok = false;
    double fps = 0;
    QString error;
};

// Encodes `frames` synthetic frames (moving gradient + noise) and measures the
// speed. Takes about 0.3-3 s per encoder at 1080p.
EncoderBenchmark benchmarkEncoder(const QString& name, QSize size = {1920, 1080}, int frames = 60);

// Encoders for `codec`, best first: those measured working (fastest first),
// then unmeasured ones, then those that failed. `bench` maps encoder name ->
// fps (negative = failed).
QStringList encoderOrder(VideoCodec codec, const QHash<QString, double>& bench);

// Suggested video bitrate (bits/s) for a quality level 0 (small) .. 2 (high).
qint64 suggestedBitrate(VideoCodec codec, QSize size, Rational fps, int quality);

} // namespace mf
