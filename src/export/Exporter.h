#pragma once
// Renders the timeline to a video file.
//
// Frames are rendered at full quality (original media, never proxies) by the
// same compositor as the preview, so the file matches what you saw. A render
// thread and an encoder thread work in parallel with a small bounded queue
// (memory stays flat). Audio is mixed by the same mixer as playback.
//
// Safety: the file is written as "<name>.part" and renamed only when complete.
// Cancel or any error removes the partial file, so no broken videos are left.
// If an encoder fails (e.g. a hardware encoder with a bad driver), the export
// restarts automatically with the next encoder for that codec.

#include "Encoders.h"
#include "RenderContext.h"

#include <QHash>
#include <QStringList>

#include <atomic>
#include <functional>

namespace mf {

struct ExportSettings {
    QString outputPath;              // final file (extension should match the codec)
    VideoCodec codec = VideoCodec::H264;
    QString encoder;                 // FFmpeg name; empty = automatic (fastest working)
    QSize size;                      // empty = project canvas; rounded to even numbers
    int quality = 2;                 // 0 small file, 1 balanced, 2 high
    qint64 videoBitrate = 0;         // bits/s; 0 = from quality
    bool audio = true;
    int audioBitrate = 192000;
    bool transparent = false;        // alpha channel (ProRes 4444 / VP9 only)
    Flicks start = 0;
    Flicks end = -1;                 // -1 = end of timeline
    int motionBlurSamples = 8;       // preview uses 4
};

struct ExportProgress {
    int frame = 0;          // frames written
    int totalFrames = 0;
    double fps = 0;         // recent speed
    double etaSeconds = -1; // -1 = unknown yet
};

struct ExportResult {
    bool ok = false;
    bool cancelled = false;
    QString error;          // human readable, empty on success
    QStringList warnings;   // e.g. "Quick Sync failed, used OpenH264"
    QString path;           // final file
    QString encoder;        // encoder actually used
    int frames = 0;
    double seconds = 0;     // wall time
    qint64 bytes = 0;
};

using ProgressFn = std::function<void(const ExportProgress&)>;

// `bench` (encoder -> fps, negative = failed) orders automatic encoder choice.
ExportResult exportVideo(const RenderContext& ctx, const ExportSettings& settings,
                         const QHash<QString, double>& bench = {}, const ProgressFn& progress = {},
                         const std::atomic<bool>* cancel = nullptr);

// Output size actually used (canvas when empty, even numbers).
QSize exportSize(const RenderContext& ctx, const ExportSettings& s);
// Number of frames and the resolved [start, end) range.
int exportFrameCount(const RenderContext& ctx, const ExportSettings& s, Flicks* start = nullptr, Flicks* end = nullptr);
// Rough file size estimate in bytes.
qint64 estimateExportBytes(const RenderContext& ctx, const ExportSettings& s);
// Problems that prevent exporting (empty timeline, folder missing, not enough
// disk space...). Empty string = OK.
QString exportProblem(const RenderContext& ctx, const ExportSettings& s);

} // namespace mf
