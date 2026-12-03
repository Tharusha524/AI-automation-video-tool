#pragma once
// AI background removal for video: every frame of a clip's range goes
// through the matte model and is written as a transparent ProRes 4444 .mov.
// Slow (about 0.2-0.5 s per frame on a laptop), so it runs as a background job.

#include "AiService.h"
#include "Flicks.h"

#include <QSize>
#include <QString>

#include <atomic>
#include <functional>

namespace mf {

struct VideoMatteResult {
    bool ok = false;
    bool cancelled = false;
    QString error;
    int frames = 0;
    QString note; // something the user should know (e.g. "no face: only the background moves")
};

// Source range [from, from + span) of videoPath -> outPath (.mov with alpha).
// maxSize limits the output size (keeps the aspect ratio). Thread-safe.
// people = modelPath is the people model (PP-HumanSeg: fast, people only);
// otherwise U²-Net (any subject, slower).
VideoMatteResult matteVideo(AiService& ai, const QString& modelPath, const QString& videoPath, Flicks from, Flicks span,
                            const QString& outPath, QSize maxSize, const std::function<void(int)>& progress = {},
                            const std::atomic<bool>* cancel = nullptr, bool people = false);

// Where the people are, as a small black-and-white video (white = person):
// used as a luma matte over the original picture, so the person keeps the
// full picture quality ("text behind people", new backgrounds). `longSide`
// limits the mask size; 50/60 fps videos get a mask at half the frame rate.
VideoMatteResult peopleMaskVideo(AiService& ai, const QString& modelPath, const QString& videoPath, const QString& outPath,
                                 int longSide = 640, const std::function<void(int)>& progress = {},
                                 const std::atomic<bool>* cancel = nullptr);

} // namespace mf
