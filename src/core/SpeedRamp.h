#pragma once
// Speed ramps: smooth slow motion / speed-up within one clip. A preset is a
// speed profile over the clip; applying it writes the time-remap curve
// (prop::TimeRemap) so video, audio, waveforms and keyframes follow it.

#include "Timeline.h"

#include <QString>
#include <QVector>

namespace mf {

struct SpeedRampPreset {
    QString id;
    QString name;
    QString description;
};
const QVector<SpeedRampPreset>& speedRampPresets();

// Applies preset `id` ("none" removes the ramp and restores normal speed).
// slow / fast: the slowest and fastest speeds used by the preset (1 = 100 %).
// mediaDuration (0 = unlimited, e.g. images) keeps the ramp inside the
// footage: if the preset would run past the end, the whole curve is scaled
// down to fit. Returns false for an unknown id.
bool applySpeedRamp(Clip& clip, const QString& id, double slow, double fast, Flicks mediaDuration);

// Speed of the preset's profile at u in [0, 1] (for drawing previews).
double speedRampProfile(const QString& id, double u, double slow, double fast);

} // namespace mf
