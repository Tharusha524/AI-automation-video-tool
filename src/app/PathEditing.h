#pragma once
// On-canvas editing of motion paths and bezier (pen) masks.
//
// The Program monitor shows the points as edit handles; this module builds
// those handles for the selected layer and applies drags and pen clicks as
// undoable edits. Handle ids:
//   motion key i          1000 + i
//   key i out / in handle 2000 + i / 3000 + i
//   mask m, point i       10000 + m*1000 + i*3 (+1 = in handle, +2 = out handle)

#include "Layers.h"
#include "MonitorPanel.h"

namespace mf {

class Project;

namespace path_edit {

constexpr int kKeyBase = 1000, kOutBase = 2000, kInBase = 3000, kMaskBase = 10000;

struct LayerSpace {
    QTransform world;  // layer content -> canvas
    QTransform parent; // parent space (position values) -> canvas
};
// Where the clip is drawn at time t (false when it isn't visible).
bool layerSpace(const RenderContext& ctx, const QString& clipId, Flicks t, LayerSpace& out);
// Mask-local -> layer content.
QTransform maskTransform(const Clip& c, const QString& maskUid, Flicks t);

// Handles and curves for the clip (project state) drawn in `space`.
FrameView::EditOverlay buildOverlay(const Clip& clip, const LayerSpace& space, Flicks t);

// Applies a drag of handle `id` to `canvasPos`. `mergeKey` joins the steps
// of one drag into one undo step.
bool dragHandle(Project& project, const LayerSpace& space, const QString& clipId, Flicks t, int id,
                QPointF canvasPos, bool alt, const QString& mergeKey);

// Pen tool (draws a new path mask on the clip).
struct PenState {
    QString clipId;
    QString maskUid;  // empty until the first click
    int point = -1;   // point being placed
    bool closed = false;
};
// phase 0 = press, 1 = drag, 2 = release. Returns true when the shape was
// closed (clicking the first point) and the pen is done.
bool penInput(Project& project, const LayerSpace& space, PenState& pen, Flicks t, QPointF canvasPos, int phase,
              double closeDistance);
// Ends the pen: masks with fewer than 3 points are removed. Returns true if a mask was kept.
bool penFinish(Project& project, PenState& pen);

} // namespace path_edit
} // namespace mf
