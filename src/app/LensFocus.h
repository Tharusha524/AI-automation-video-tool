#pragma once
// "Blur the background" like a camera: a focus map says how sharp each place
// is (white = in focus, black = far behind the person). It comes from the
// depth (Depth Anything V2 Small) around the person's depth (the people
// model). The look uses it as a luma matte between a light and a strong
// lens blur, so far things blur more than near ones.

#include "AiService.h"
#include "VideoMatte.h"

#include <QImage>
#include <QString>

#include <atomic>
#include <functional>

namespace mf {

// One picture -> its focus map (grayscale, `size`). peopleModel may be empty
// (then the nearest part is in focus). pivot: in/out, the focus depth of the
// last frame (< 0: none); it moves slowly so a video does not pump.
QImage focusMapOf(AiService& ai, const QString& depthModel, const QString& peopleModel, const QImage& picture, QSize size,
                  QString* err = nullptr, double* pivot = nullptr);

// A video -> a small black-and-white focus video (about 8 frames a second,
// `longSide` pixels). Thread-safe; progress 0..100.
VideoMatteResult focusMapVideo(AiService& ai, const QString& depthModel, const QString& peopleModel, const QString& videoPath,
                               const QString& outPath, int longSide = 320, const std::function<void(int)>& progress = {},
                               const std::atomic<bool>* cancel = nullptr);

} // namespace mf
