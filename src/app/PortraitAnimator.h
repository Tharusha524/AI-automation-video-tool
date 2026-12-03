#pragma once
// "Animate this picture" (AI, offline): a face in a photo turns its head a
// little, blinks and, with a voice, talks. LivePortrait (MIT, KwaiVGI),
// with YuNet (MIT) finding the face instead of LivePortrait's
// non-commercial InsightFace models. Slow on a laptop (several seconds per
// frame), so it runs as a background job; frames are made at 12 fps and the
// in-between frames blended, written as a 24 fps ProRes .mov.

#include "AiService.h"
#include "PortraitMotion.h"
#include "VideoMatte.h"

#include <QString>

#include <atomic>
#include <functional>

namespace mf {

struct PortraitOptions {
    double seconds = 6;          // length (with a voice: the voice's length, up to 30 s)
    portrait::Liveliness how = portrait::Liveliness::Gentle;
    QString voicePath;           // optional: the mouth follows this sound
    int longSide = 1080;         // the video's size limit
    double fps = 12;             // frames made per second (written at twice this)
};

// The files LivePortrait needs in its folder (the converted warping model).
QStringList portraitModelFiles();
// Picture -> outPath (.mov). modelDir: the LivePortrait folder; facesModel:
// YuNet. Thread-safe; progress 0..100.
VideoMatteResult animatePortrait(AiService& ai, const QString& modelDir, const QString& facesModel, const QString& imagePath,
                                 const PortraitOptions& options, const QString& outPath,
                                 const std::function<void(int)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

} // namespace mf
