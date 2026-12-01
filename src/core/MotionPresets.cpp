#include "MotionPresets.h"

#include <QJsonObject>

#include <algorithm>

namespace mf {

const QVector<MotionPreset>& motionPresets()
{
    static const QVector<MotionPreset> p = {
        {"none", "None (remove motion)", "Removes position, scale, rotation and opacity animation."},
        {"kenburns-in", "Ken Burns In", "Slow push-in: the image grows gently over the whole clip."},
        {"kenburns-out", "Ken Burns Out", "Slow pull-out: starts close and widens."},
        {"pan-right", "Pan Right", "Slow sideways drift to the right (slightly enlarged so edges stay covered)."},
        {"pan-left", "Pan Left", "Slow sideways drift to the left."},
        {"pop-in", "Pop In", "Grows from nothing with a small bounce, then stays."},
        {"slide-left", "Slide In from Left", "Slides in from the left edge and settles."},
        {"slide-right", "Slide In from Right", "Slides in from the right edge and settles."},
        {"slide-up", "Rise Up", "Rises from below while fading in."},
        {"fade", "Fade In & Out", "Fades in at the start and out at the end."},
        {"spin-in", "Spin In", "Spins in from a quarter turn while growing."},
        {"float", "Float", "Gentle up-and-down floating, like a logo hovering."},
        {"zoom-punch", "Zoom Punch", "Quick zoom kick at the start that settles (great on a beat)."},
    };
    return p;
}

namespace {
Keyframe key(Flicks t, double v, Easing e = Easing::easeInOut())
{
    Keyframe k;
    k.time = t;
    k.value = v;
    k.out = e;
    return k;
}

void setKeys(Clip& c, const QString& name, QVector<Keyframe> keys)
{
    // Reversed clips run backwards in source time: keep keys sorted.
    std::sort(keys.begin(), keys.end(), [](const Keyframe& a, const Keyframe& b) { return a.time < b.time; });
    Property p;
    p.value = keys.isEmpty() ? prop::defaultValue(name) : keys.first().value;
    p.keys = std::move(keys);
    c.props[name] = p;
}
} // namespace

bool applyMotionPreset(Clip& c, const QString& id, QSizeF canvas, double strength)
{
    bool known = false;
    for (const MotionPreset& p : motionPresets())
        known = known || p.id == id;
    if (!known)
        return false;

    // Clear previous motion (keep static values of other properties).
    for (const QString& n : {prop::PosX, prop::PosY, prop::ScaleX, prop::ScaleY, prop::Rotation, prop::Opacity})
        c.props.remove(n);
    if (id == QLatin1String("none"))
        return true;

    // Keyframes are in source time: from the clip's first to last frame.
    const Flicks t0 = c.sourceTime(c.start);
    const Flicks t1 = c.sourceTime(c.end());
    const Flicks len = std::abs(t1 - t0);
    auto secs = [&](double s) { return t0 + (c.reversed ? -1 : 1) * std::min(time::fromSeconds(s), len); };
    const double s = strength;
    const double w = canvas.width(), h = canvas.height();

    auto scaleBoth = [&](QVector<Keyframe> keys) {
        setKeys(c, prop::ScaleX, keys);
        setKeys(c, prop::ScaleY, keys);
    };

    if (id == QLatin1String("kenburns-in")) {
        scaleBoth({key(t0, 100, Easing::linear()), key(t1, 100 + 12 * s)});
    } else if (id == QLatin1String("kenburns-out")) {
        scaleBoth({key(t0, 100 + 12 * s, Easing::linear()), key(t1, 100)});
    } else if (id == QLatin1String("pan-right") || id == QLatin1String("pan-left")) {
        const double d = 0.04 * w * s * (id == QLatin1String("pan-right") ? 1 : -1);
        scaleBoth({key(t0, 100 + 10 * s)}); // static zoom so edges never show
        setKeys(c, prop::PosX, {key(t0, -d, Easing::linear()), key(t1, d)});
    } else if (id == QLatin1String("pop-in")) {
        scaleBoth({key(t0, 0, Easing::backOut()), key(secs(0.5), 100)});
    } else if (id == QLatin1String("slide-left") || id == QLatin1String("slide-right")) {
        const double from = (id == QLatin1String("slide-left") ? -1 : 1) * w * 0.6 * s;
        setKeys(c, prop::PosX, {key(t0, from, Easing::expoOut()), key(secs(0.7), 0)});
        setKeys(c, prop::Opacity, {key(t0, 0, Easing::easeOut()), key(secs(0.3), 100)});
    } else if (id == QLatin1String("slide-up")) {
        setKeys(c, prop::PosY, {key(t0, 0.12 * h * s, Easing::expoOut()), key(secs(0.8), 0)});
        setKeys(c, prop::Opacity, {key(t0, 0, Easing::easeOut()), key(secs(0.5), 100)});
    } else if (id == QLatin1String("fade")) {
        const Flicks f = std::min(time::fromSeconds(0.5), len / 3);
        const int dir = c.reversed ? -1 : 1;
        setKeys(c, prop::Opacity, {key(t0, 0, Easing::easeOut()), key(t0 + dir * f, 100, Easing::hold()),
                                   key(t1 - dir * f, 100, Easing::easeIn()), key(t1, 0)});
    } else if (id == QLatin1String("spin-in")) {
        setKeys(c, prop::Rotation, {key(t0, -90 * s, Easing::expoOut()), key(secs(0.8), 0)});
        scaleBoth({key(t0, 20, Easing::expoOut()), key(secs(0.8), 100)});
        setKeys(c, prop::Opacity, {key(t0, 0, Easing::easeOut()), key(secs(0.3), 100)});
    } else if (id == QLatin1String("float")) {
        // Sine-like float: one up-down cycle every 3 seconds.
        QVector<Keyframe> ks;
        const double amp = 0.015 * h * s;
        const Flicks cycle = time::fromSeconds(3.0);
        int i = 0;
        for (Flicks t = t0; t <= t1; t += cycle / 2, ++i)
            ks.push_back(key(t, (i % 2 ? amp : -amp)));
        if (ks.size() < 2)
            ks.push_back(key(t1, amp));
        setKeys(c, prop::PosY, ks);
    } else if (id == QLatin1String("zoom-punch")) {
        scaleBoth({key(t0, 100 + 18 * s, Easing::expoOut()), key(secs(0.35), 100)});
    }
    return true;
}

bool applyMotionPresetRelative(Clip& c, const QString& id, QSizeF canvas, double strength)
{
    // The layer's resting value for each property: its static value, else the
    // base remembered when a preset was last applied (entrances start at
    // opacity / scale 0, so the first frame is not a reliable base), else the
    // value at the clip's first frame.
    const QJsonObject stored = c.content.value(kMotionBaseKey).toObject();
    const Flicks first = c.sourceTime(c.start);
    auto baseOf = [&](const QString& n) {
        if (c.props.contains(n) && !c.props.value(n).animated())
            return c.props.value(n).value;
        if (stored.contains(n))
            return stored.value(n).toDouble();
        return propertyValue(c.props, n, first);
    };
    struct Base { QString name; double value; bool multiply; };
    QVector<Base> bases;
    for (const QString& n : {prop::PosX, prop::PosY, prop::Rotation})
        bases.push_back({n, baseOf(n), false});
    for (const QString& n : {prop::ScaleX, prop::ScaleY, prop::Opacity})
        bases.push_back({n, baseOf(n), true});

    if (!applyMotionPreset(c, id, canvas, strength))
        return false;
    QJsonObject remembered;
    for (const Base& b : bases) {
        const bool had = c.props.contains(b.name);
        Property& p = c.props[b.name];
        if (!had)
            p.value = prop::defaultValue(b.name);
        auto adjust = [&](double v) { return b.multiply ? v * b.value / 100.0 : v + b.value; };
        p.value = adjust(p.value);
        for (Keyframe& k : p.keys)
            k.value = adjust(k.value);
        remembered[b.name] = b.value;
    }
    if (id == QLatin1String("none"))
        c.content.remove(kMotionBaseKey);
    else
        c.content[kMotionBaseKey] = remembered;
    return true;
}

} // namespace mf
