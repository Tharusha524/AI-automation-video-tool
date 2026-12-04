#pragma once
// Follow the person: when a picture is bigger than the canvas (a landscape
// video in a vertical video, a "cover" fit), the visible part moves the way a
// camera operator would move it: it stays still while the main face stays
// near the middle, and glides to it when it leaves (never past the edge).
// Faces come from the clip analysis (YuNet, about once per second).

#include "ClipAnalysis.h"
#include "Timeline.h"

#include <QSizeF>

namespace mf {

struct FollowOptions {
    double deadZone = 0.12;   // part of the visible width/height the face may move before the camera follows
    double minMove = 0.6;     // seconds a move takes at least
    double maxMove = 1.4;     // ... and at most (longer for longer moves)
};

// Sets AnchorX / AnchorY on `c` (keyframes in source time when the camera
// moves, one value when it does not) for [c.sourceIn, c.sourceIn + c.duration).
// native: the media's size; scalePercent: the clip's scale (the size at
// 100 % is the picture fitted inside the canvas). Returns false and changes
// nothing when there is no room to move or no face in that part.
bool followFace(Clip& c, const ClipAnalysis& analysis, QSizeF native, QSizeF canvas, double scalePercent,
                const FollowOptions& options = {});

} // namespace mf
