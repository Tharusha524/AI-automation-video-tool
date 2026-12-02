#pragma once
// One-click motion presets. Each writes ordinary keyframes (position, scale,
// rotation, opacity) over the clip's length, so the result can be edited in
// the Inspector and curve editor like any hand-made animation.

#include "Timeline.h"

#include <QSizeF>
#include <QStringList>

namespace mf {

struct MotionPreset {
    QString id;
    QString name;
    QString description;
    bool camera = false; // for Camera layers (2.5D camera moves)
};

const QVector<MotionPreset>& motionPresets();

// Applies preset `id` to `clip` (replacing its transform/opacity keyframes).
// `canvas` is the project size; `strength` scales the movement (1 = default).
// Returns false for an unknown id.
bool applyMotionPreset(Clip& clip, const QString& id, QSizeF canvas, double strength = 1.0);

// Same, but relative to the layer's current placement: the movement is added
// to its position / rotation at the clip's first frame and scale / opacity are
// multiplied by its values there (so a photo fitted at 48 % keeps its size,
// a logo placed at the corner moves from there). Used by the Inspector.
// Key in Clip::content holding the resting transform remembered by the
// relative variant (and by the template generator).
inline constexpr const char* kMotionBaseKey = "motionBase";
bool applyMotionPresetRelative(Clip& clip, const QString& id, QSizeF canvas, double strength = 1.0);

} // namespace mf
