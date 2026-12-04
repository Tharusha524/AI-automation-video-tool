#pragma once
// "Animate this picture" (AI, offline): a face in a photo turns its head a
// little, blinks and, with a voice, talks. LivePortrait (MIT, KwaiVGI),
// with YuNet (MIT) finding the face instead of LivePortrait's
// non-commercial InsightFace models. Slow on a laptop (several seconds per
// made face), so it runs as a background job. With a voice faces are made
// at 12 fps; without one the face makes a short loop (3 to 6 s, at 8 fps)
// that plays again and again while the background drifts on. The frames in
// between are mixed; written as a 24 fps ProRes .mov.

#include "AiService.h"
#include "PortraitMotion.h"
#include "VideoMatte.h"

#include <QRectF>
#include <QString>

#include <atomic>
#include <functional>

namespace mf {

struct PortraitOptions {
    double seconds = 6;          // length (with a voice: the voice's length, up to 30 s)
    portrait::Liveliness how = portrait::Liveliness::Gentle;
    QString voicePath;           // optional: the mouth follows this sound
    int longSide = 1080;         // the video's size limit
    double fps = 12;             // faces made per second with a voice (2/3 of it without); written at twice this
    QRectF faceBox;              // the face marked by hand (forehead to chin); empty: found by YuNet
    bool faceNeeded = true;      // false: with no face found, only the background moves
    QString depthModel;          // Depth Anything V2 Small: the background moves in 3D (empty: it stays still)
};

// Depth Anything V2 (Small): the picture -> 0 (far) .. 1 (near) at its size,
// smoothed (portrait::smoothDepth). longSide: the model's input size (518
// for detail; smaller is faster). Empty on failure.
std::vector<float> depthMap(AiService& ai, const QString& model, const QImage& picture, QString* err = nullptr,
                            int longSide = 518);

// The files LivePortrait needs in its folder (the converted warping model).
QStringList portraitModelFiles();
// Picture -> outPath (.mov). modelDir: the LivePortrait folder; facesModel:
// YuNet. Thread-safe; progress 0..100. Without a face (and with
// faceNeeded = false and a depth model) only the background moves; the
// result's note says so.
VideoMatteResult animatePortrait(AiService& ai, const QString& modelDir, const QString& facesModel, const QString& imagePath,
                                 const PortraitOptions& options, const QString& outPath,
                                 const std::function<void(int)>& progress = {}, const std::atomic<bool>* cancel = nullptr);

} // namespace mf
