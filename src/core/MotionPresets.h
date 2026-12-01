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
};

const QVector<MotionPreset>& motionPresets();

// Applies preset `id` to `clip` (replacing its transform/opacity keyframes).
// `canvas` is the project size; `strength` scales the movement (1 = default).
// Returns false for an unknown id.
bool applyMotionPreset(Clip& clip, const QString& id, QSizeF canvas, double strength = 1.0);

} // namespace mf
