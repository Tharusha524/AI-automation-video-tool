#pragma once
// Motion paths: curved movement between position keyframes.
//
// Position X keys can carry bezier handles (Keyframe::spatialIn/Out, in
// position units, relative to the key). When any handle is set, the layer
// moves along the curve through the keys instead of in straight lines: the
// position X easing gives the progress and the speed along the curve is
// kept even (arc length), as in After Effects. Projects without handles
// behave exactly as before.

#include "Timeline.h"

#include <QPointF>
#include <QVector>

namespace mf {

struct PathKey {
    Flicks time = 0;     // source time
    QPointF pos;         // position at the key
    QPointF in, out;     // handles relative to pos
};

// True when the position keys have curve handles.
bool hasMotionPath(const Clip& c);
// The keys of the position animation (empty when position isn't animated).
QVector<PathKey> motionPathKeys(const Clip& c);
// Position (PosX, PosY) at timeline time t, following the curve when there is one.
QPointF layerPosition(const Clip& c, Flicks t);
QPointF layerPositionAtSource(const Clip& c, Flicks sourceTime);
// Direction of travel at timeline time t in degrees, clockwise from +x (the
// same sense as Rotation). 0 when the layer doesn't move.
double pathAngle(const Clip& c, Flicks t);
// The path as a polyline (parent coordinates), for drawing.
QVector<QPointF> samplePath(const Clip& c, int perSegment = 24);

// Editing. All return false when position has fewer than 2 keys.
// Gives X and Y keys at the same times (curve editing needs both).
bool syncPositionKeys(Clip& c);
// Smooth curve through all keys (Catmull-Rom handles).
bool smoothMotionPath(Clip& c);
// Removes all handles (straight lines again).
bool straightMotionPath(Clip& c);
// Sets one handle of key `index` (relative to the key). With `mirror` the
// opposite handle points the other way (smooth point).
bool setPathHandle(Clip& c, int index, bool outHandle, QPointF rel, bool mirror = true);
// Moves key `index` to a new position.
bool movePathKey(Clip& c, int index, QPointF pos);

} // namespace mf
