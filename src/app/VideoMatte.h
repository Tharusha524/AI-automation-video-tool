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
};

// Source range [from, from + span) of videoPath -> outPath (.mov with alpha).
// maxSize limits the output size (keeps the aspect ratio). Thread-safe.
// people = modelPath is the people model (PP-HumanSeg: fast, people only);
// otherwise U²-Net (any subject, slower).
VideoMatteResult matteVideo(AiService& ai, const QString& modelPath, const QString& videoPath, Flicks from, Flicks span,
                            const QString& outPath, QSize maxSize, const std::function<void(int)>& progress = {},
                            const std::atomic<bool>* cancel = nullptr, bool people = false);

} // namespace mf
