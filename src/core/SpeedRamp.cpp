#include "SpeedRamp.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mf {

const QVector<SpeedRampPreset>& speedRampPresets()
{
    static const QVector<SpeedRampPreset> list = {
        {"none", "Normal speed (no ramp)", "Removes the speed ramp."},
        {"slowmo-middle", "Slow motion in the middle", "Normal speed, smoothly into slow motion, and back."},
        {"slow-down", "Slow down", "Starts at normal speed and glides into slow motion."},
        {"speed-up", "Speed up", "Starts at normal speed and accelerates."},
        {"hero", "Hero ramp (fast · slow · fast)", "Fast, dramatic slow motion in the middle, fast again: action shots."},
        {"freeze-middle", "Freeze in the middle", "Plays, holds a frozen frame in the middle, then continues."},
    };
    return list;
}

namespace {
// 0 -> 1 smoothly between a and b.
double ease(double u, double a, double b)
{
    if (u <= a)
        return 0;
    if (u >= b)
        return 1;
    const double x = (u - a) / (b - a);
    return 0.5 - 0.5 * std::cos(x * std::numbers::pi);
}
} // namespace

double speedRampProfile(const QString& id, double u, double slow, double fast)
{
    if (id == QLatin1String("slowmo-middle")) {
        const double in = ease(u, 0.2, 0.4), out = ease(u, 0.6, 0.8);
        return 1.0 + (slow - 1.0) * (in - out);
    }
    if (id == QLatin1String("slow-down"))
        return 1.0 + (slow - 1.0) * ease(u, 0.25, 0.6);
    if (id == QLatin1String("speed-up"))
        return 1.0 + (fast - 1.0) * ease(u, 0.25, 0.75);
    if (id == QLatin1String("hero")) {
        const double in = ease(u, 0.15, 0.4), out = ease(u, 0.6, 0.85);
        return fast + (slow - fast) * (in - out);
    }
    if (id == QLatin1String("freeze-middle")) {
        const double in = ease(u, 0.4, 0.45), out = ease(u, 0.6, 0.65);
        return 1.0 - (in - out);
    }
    return 1.0;
}

bool applySpeedRamp(Clip& c, const QString& id, double slow, double fast, Flicks mediaDuration)
{
    bool known = false;
    for (const SpeedRampPreset& p : speedRampPresets())
        known = known || p.id == id;
    if (!known)
        return false;
    // Where the clip currently starts in the source (also for an existing ramp).
    const Flicks startSource = c.sourceTime(c.start);
    c.props.remove(prop::TimeRemap);
    c.reversed = false;
    if (id == QLatin1String("none"))
        return true;
    slow = std::clamp(slow, 0.05, 1.0);
    fast = std::clamp(fast, 1.0, 10.0);
    // Integrate the speed profile: source position at 40 points.
    constexpr int kKeys = 40;
    const double base = c.speed > 0 ? c.speed : 1.0;
    const double len = time::toSeconds(c.duration);
    QVector<double> pos(kKeys + 1);
    pos[0] = 0;
    constexpr int kSub = 16;
    for (int k = 0; k < kKeys; ++k) {
        double acc = 0;
        for (int j = 0; j < kSub; ++j) {
            const double u = (k + (j + 0.5) / kSub) / kKeys;
            acc += speedRampProfile(id, u, slow, fast) * base;
        }
        pos[k + 1] = pos[k] + acc / kSub * len / kKeys;
    }
    // Keep inside the footage: scale the whole curve if it would overrun.
    const double s0 = time::toSeconds(startSource);
    if (mediaDuration > 0) {
        const double room = time::toSeconds(mediaDuration) - s0;
        if (room > 0 && pos[kKeys] > room) {
            const double k = room / pos[kKeys];
            for (double& p : pos)
                p *= k;
        }
    }
    Property remap;
    for (int k = 0; k <= kKeys; ++k) {
        Keyframe key;
        key.time = Flicks(double(c.duration) * k / kKeys);
        key.value = s0 + pos[k];
        key.out = Easing::linear();
        remap.keys.push_back(key);
    }
    remap.value = s0;
    c.props[prop::TimeRemap] = remap;
    c.sourceIn = startSource;
    return true;
}

} // namespace mf
