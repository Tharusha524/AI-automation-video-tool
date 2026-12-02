#include "AudioGain.h"

#include <algorithm>

namespace mf::audio {

double fadeGain(const Clip& c, Flicks t)
{
    const double in = c.props.value(prop::FadeIn).value;
    const double out = c.props.value(prop::FadeOut).value;
    if (in <= 0 && out <= 0)
        return 1.0;
    const double x = time::toSeconds(t - c.start);
    const double left = time::toSeconds(c.end() - t);
    double g = 1.0;
    auto curve = [](double u) {
        u = std::clamp(u, 0.0, 1.0);
        const double s = std::sin(u * 1.5707963267948966);
        return s * s;
    };
    if (in > 0 && x < in)
        g *= curve(x / in);
    if (out > 0 && left < out)
        g *= curve(left / out);
    return g;
}

double clipGain(const Clip& c, Flicks t)
{
    const auto it = c.props.constFind(prop::Volume);
    const double db = it == c.props.constEnd() ? 0.0 : it->valueAt(c.sourceTime(t));
    return dbToGain(db) * fadeGain(c, t);
}

void panGains(double pan, float* left, float* right)
{
    const double p = std::clamp(pan / 100.0, -1.0, 1.0);
    *left = float(p > 0 ? 1.0 - p : 1.0);
    *right = float(p < 0 ? 1.0 + p : 1.0);
}

bool duckClip(Clip& music, const QVector<std::pair<Flicks, Flicks>>& speech, double duckDb, Flicks attack,
              Flicks release)
{
    // Ranges padded by attack/release, clipped to the clip, merged.
    QVector<std::pair<Flicks, Flicks>> r;
    for (const auto& [a, b] : speech) {
        const Flicks s = std::max(music.start, a);
        const Flicks e = std::min(music.end(), b);
        if (e > s)
            r.push_back({s, e});
    }
    if (r.isEmpty())
        return false;
    std::sort(r.begin(), r.end());
    QVector<std::pair<Flicks, Flicks>> merged;
    for (const auto& x : r) {
        // Ranges closer than attack + release would bounce up and down: join them.
        if (!merged.isEmpty() && x.first - merged.back().second <= attack + release)
            merged.back().second = std::max(merged.back().second, x.second);
        else
            merged.push_back(x);
    }
    const Property old = music.props.value(prop::Volume);
    const double base = old.animated() ? old.keys.first().value : old.value;
    const double low = base - std::abs(duckDb);
    QVector<std::pair<Flicks, double>> pts; // timeline time -> dB
    for (const auto& [s, e] : merged) {
        const Flicks downStart = std::max(music.start, s - attack);
        const Flicks upEnd = std::min(music.end(), e + release);
        if (downStart < s)
            pts.push_back({downStart, base});
        pts.push_back({s, low});
        pts.push_back({e, low});
        if (upEnd > e)
            pts.push_back({upEnd, base});
    }
    Property p;
    p.value = base;
    for (const auto& [t, db] : pts) {
        Keyframe k;
        k.time = music.sourceTime(t);
        k.value = db;
        k.out = Easing::easeInOut();
        p.keys.push_back(k);
    }
    std::sort(p.keys.begin(), p.keys.end(), [](const Keyframe& a, const Keyframe& b) { return a.time < b.time; });
    // Drop duplicate times (ranges touching the clip edges).
    p.keys.erase(std::unique(p.keys.begin(), p.keys.end(),
                             [](const Keyframe& a, const Keyframe& b) { return a.time == b.time; }),
                 p.keys.end());
    music.props[prop::Volume] = p;
    return true;
}

} // namespace mf::audio
