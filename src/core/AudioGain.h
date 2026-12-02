#pragma once
// Audio clip gain: volume (dB, keyframeable), pan, fade in/out, plus the
// master safety limiter and keyframe generation for music ducking. Pure
// functions shared by playback, export and the timeline display.

#include "Timeline.h"

#include <QVector>

#include <cmath>
#include <utility>

namespace mf::audio {

inline double dbToGain(double db) { return db <= -60.0 ? 0.0 : std::pow(10.0, db / 20.0); }
inline double gainToDb(double g) { return g <= 1e-6 ? -120.0 : 20.0 * std::log10(g); }

// Fade envelope (0..1) of clip c at timeline time t (S-curve fades).
double fadeGain(const Clip& c, Flicks t);
// Volume (keyframed dB) x fades, as a linear factor.
double clipGain(const Clip& c, Flicks t);
// Balance law: centre = 1/1, full right = 0/1.
void panGains(double pan, float* left, float* right);

// Transparent below -1 dBFS, then a smooth knee that never exceeds 1.0
// (prevents crackling when clips add up above full scale).
inline float softLimit(float x)
{
    constexpr float k = 0.891f; // -1 dBFS
    const float a = std::abs(x);
    if (a <= k)
        return x;
    const float y = k + (1.0f - k) * std::tanh((a - k) / (1.0f - k));
    return x < 0 ? -y : y;
}

// Volume keyframes that lower `music` by duckDb during `speech` ranges
// (timeline times), ramping down `attack` before each range and back up
// `release` after it. Replaces the clip's volume animation; the level outside
// speech stays at the clip's current static volume. Returns false if no
// range overlaps the clip.
bool duckClip(Clip& music, const QVector<std::pair<Flicks, Flicks>>& speech, double duckDb, Flicks attack,
              Flicks release);

} // namespace mf::audio
