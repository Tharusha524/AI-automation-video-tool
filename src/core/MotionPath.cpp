#include "MotionPath.h"

#include <QLineF>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mf {

namespace {

struct Seg {
    QPointF p0, p1, p2, p3;
};

QPointF bez(const Seg& g, double s)
{
    const double a = 1 - s;
    return a * a * a * g.p0 + 3 * a * a * s * g.p1 + 3 * a * s * s * g.p2 + s * s * s * g.p3;
}

QPointF bezD(const Seg& g, double s)
{
    const double a = 1 - s;
    return 3 * a * a * (g.p1 - g.p0) + 6 * a * s * (g.p2 - g.p1) + 3 * s * s * (g.p3 - g.p2);
}

double len(QPointF p) { return std::hypot(p.x(), p.y()); }

const Property* positionTiming(const Clip& c)
{
    const auto x = c.props.constFind(prop::PosX), y = c.props.constFind(prop::PosY);
    if (x != c.props.constEnd() && x->keys.size() >= 2)
        return &*x;
    if (y != c.props.constEnd() && y->keys.size() >= 2)
        return &*y;
    return nullptr;
}

QPointF plainPosition(const Clip& c, Flicks st)
{
    return {propertyValue(c.props, prop::PosX, st), propertyValue(c.props, prop::PosY, st)};
}

Seg segment(const QVector<PathKey>& k, int i)
{
    return {k[i].pos, k[i].pos + k[i].out, k[i + 1].pos + k[i + 1].in, k[i + 1].pos};
}

// Curve parameter at fraction f (0..1) of the segment's length.
double paramAtFraction(const Seg& g, double f)
{
    constexpr int kN = 32;
    double acc[kN + 1];
    acc[0] = 0;
    QPointF prev = g.p0;
    for (int i = 1; i <= kN; ++i) {
        const QPointF p = bez(g, double(i) / kN);
        acc[i] = acc[i - 1] + len(p - prev);
        prev = p;
    }
    if (acc[kN] < 1e-9)
        return f;
    const double target = std::clamp(f, 0.0, 1.0) * acc[kN];
    const int j = int(std::lower_bound(acc + 1, acc + kN + 1, target) - acc);
    const int i = std::clamp(j, 1, kN);
    const double span = acc[i] - acc[i - 1];
    const double w = span > 1e-12 ? (target - acc[i - 1]) / span : 0.0;
    return (i - 1 + w) / kN;
}

struct Located {
    int seg = -1;   // -1: before the first key / after the last
    double e = 0;   // eased progress (may overshoot 0..1)
};

Located locate(const QVector<PathKey>& keys, const Property& timing, Flicks st)
{
    Located l;
    if (keys.size() < 2)
        return l;
    if (st <= keys.first().time) {
        l.seg = 0;
        l.e = 0;
        return l;
    }
    if (st >= keys.last().time) {
        l.seg = int(keys.size()) - 2;
        l.e = 1;
        return l;
    }
    int i = 0;
    while (i + 2 < keys.size() && st >= keys[i + 1].time)
        ++i;
    l.seg = i;
    const double u = double(st - keys[i].time) / double(std::max<Flicks>(1, keys[i + 1].time - keys[i].time));
    const int ti = timing.keyIndexAt(keys[i].time);
    l.e = ti >= 0 ? timing.keys[ti].out.apply(u) : u;
    return l;
}

QPointF pathPoint(const Seg& g, double e)
{
    if (e >= 0 && e <= 1)
        return bez(g, paramAtFraction(g, e));
    // Overshoot ("back" easing): continue along the end direction.
    const double L = len(g.p3 - g.p0) + 1e-12;
    QPointF d = e < 0 ? bezD(g, 0) : bezD(g, 1);
    if (len(d) < 1e-9)
        d = g.p3 - g.p0;
    d /= std::max(1e-9, len(d));
    // Use the chord length as a stand-in for the curve length (only for the overshoot).
    return e < 0 ? g.p0 + d * (e * L) : g.p3 + d * ((e - 1) * L);
}

Property& positionProp(Clip& c, const QString& name)
{
    Property& p = c.props[name];
    return p;
}

} // namespace

QVector<PathKey> motionPathKeys(const Clip& c)
{
    QVector<PathKey> out;
    const Property* timing = positionTiming(c);
    if (!timing)
        return out;
    const auto x = c.props.constFind(prop::PosX);
    const bool xKeys = x != c.props.constEnd() && x->keys.size() >= 2;
    for (const Keyframe& k : timing->keys) {
        PathKey p;
        p.time = k.time;
        p.pos = plainPosition(c, k.time);
        if (xKeys) {
            p.in = k.spatialIn;
            p.out = k.spatialOut;
        }
        out.push_back(p);
    }
    return out;
}

bool hasMotionPath(const Clip& c)
{
    const auto x = c.props.constFind(prop::PosX);
    if (x == c.props.constEnd() || x->keys.size() < 2)
        return false;
    for (const Keyframe& k : x->keys)
        if (!k.spatialIn.isNull() || !k.spatialOut.isNull())
            return true;
    return false;
}

QPointF layerPositionAtSource(const Clip& c, Flicks st)
{
    if (!hasMotionPath(c))
        return plainPosition(c, st);
    const QVector<PathKey> keys = motionPathKeys(c);
    const Located l = locate(keys, c.props.value(prop::PosX), st);
    if (l.seg < 0)
        return plainPosition(c, st);
    return pathPoint(segment(keys, l.seg), l.e);
}

QPointF layerPosition(const Clip& c, Flicks t)
{
    return layerPositionAtSource(c, c.sourceTime(t));
}

double pathAngle(const Clip& c, Flicks t)
{
    const QVector<PathKey> keys = motionPathKeys(c);
    if (keys.size() < 2)
        return 0;
    const Flicks st = c.sourceTime(t);
    QPointF d;
    const Located l = locate(keys, hasMotionPath(c) ? c.props.value(prop::PosX) : Property{}, st);
    if (hasMotionPath(c)) {
        const Seg g = segment(keys, l.seg);
        d = bezD(g, paramAtFraction(g, std::clamp(l.e, 0.0, 1.0)));
    } else {
        const Flicks dt = time::fromSeconds(0.01);
        d = plainPosition(c, st + dt) - plainPosition(c, st - dt);
    }
    if (len(d) < 1e-6) {
        // Not moving at this instant: use the direction of the current segment.
        int i = std::max(0, l.seg);
        d = keys[i + 1].pos - keys[i].pos;
        // A segment where the layer stands still: look for the nearest moving one.
        for (int j = 1; len(d) < 1e-6 && j < keys.size(); ++j) {
            const int a = i - j, b = i + j;
            if (b + 1 < keys.size())
                d = keys[b + 1].pos - keys[b].pos;
            if (len(d) < 1e-6 && a >= 0)
                d = keys[a + 1].pos - keys[a].pos;
        }
        if (len(d) < 1e-6)
            return 0;
    }
    return std::atan2(d.y(), d.x()) * 180.0 / std::numbers::pi;
}

QVector<QPointF> samplePath(const Clip& c, int perSegment)
{
    QVector<QPointF> out;
    const QVector<PathKey> keys = motionPathKeys(c);
    if (keys.size() < 2)
        return out;
    perSegment = std::max(2, perSegment);
    const bool curve = hasMotionPath(c);
    for (int i = 0; i + 1 < keys.size(); ++i) {
        const Seg g = segment(keys, i);
        for (int j = i == 0 ? 0 : 1; j <= perSegment; ++j) {
            const double f = double(j) / perSegment;
            if (curve) {
                out.push_back(bez(g, f));
            } else {
                // X and Y may have their own timing: follow the real movement.
                const Flicks st = keys[i].time + Flicks(double(keys[i + 1].time - keys[i].time) * f);
                out.push_back(plainPosition(c, st));
            }
        }
    }
    return out;
}

bool syncPositionKeys(Clip& c)
{
    if (!positionTiming(c))
        return false;
    QVector<Flicks> times;
    for (const QString& n : {prop::PosX, prop::PosY})
        for (const Keyframe& k : c.props.value(n).keys)
            if (!times.contains(k.time))
                times.push_back(k.time);
    std::sort(times.begin(), times.end());
    if (times.size() < 2)
        return false;
    // Values first (from the current animation), then the keys.
    QVector<QPointF> pos;
    for (Flicks t : times)
        pos.push_back(plainPosition(c, t));
    Property& x = positionProp(c, prop::PosX);
    Property& y = positionProp(c, prop::PosY);
    for (int i = 0; i < times.size(); ++i) {
        if (x.keyIndexAt(times[i]) < 0)
            x.setKey(times[i], pos[i].x());
        if (y.keyIndexAt(times[i]) < 0)
            y.setKey(times[i], pos[i].y());
    }
    // Keep the Y timing the same as X so the point moves along the curve.
    for (int i = 0; i < x.keys.size(); ++i) {
        const int j = y.keyIndexAt(x.keys[i].time);
        if (j >= 0)
            y.keys[j].out = x.keys[i].out;
    }
    return true;
}

bool smoothMotionPath(Clip& c)
{
    if (!syncPositionKeys(c))
        return false;
    Property& x = c.props[prop::PosX];
    const QVector<PathKey> keys = motionPathKeys(c);
    const int n = int(keys.size());
    for (int i = 0; i < n; ++i) {
        QPointF tan;
        if (i > 0 && i + 1 < n)
            tan = (keys[i + 1].pos - keys[i - 1].pos) / 6.0;
        else if (n > 2 && i == 0)
            tan = (keys[1].pos - keys[0].pos) / 3.0;
        else if (n > 2)
            tan = (keys[n - 1].pos - keys[n - 2].pos) / 3.0;
        x.keys[i].spatialOut = i + 1 < n ? tan : QPointF();
        x.keys[i].spatialIn = i > 0 ? -tan : QPointF();
    }
    return true;
}

bool straightMotionPath(Clip& c)
{
    auto it = c.props.find(prop::PosX);
    if (it == c.props.end() || it->keys.size() < 2)
        return positionTiming(c) != nullptr;
    for (Keyframe& k : it->keys)
        k.spatialIn = k.spatialOut = QPointF();
    return true;
}

bool setPathHandle(Clip& c, int index, bool outHandle, QPointF rel, bool mirror)
{
    if (!syncPositionKeys(c))
        return false;
    Property& x = c.props[prop::PosX];
    if (index < 0 || index >= x.keys.size())
        return false;
    Keyframe& k = x.keys[index];
    (outHandle ? k.spatialOut : k.spatialIn) = rel;
    if (mirror) {
        const bool otherExists = outHandle ? index > 0 : index + 1 < x.keys.size();
        if (otherExists)
            (outHandle ? k.spatialIn : k.spatialOut) = -rel;
    }
    // The first key has no "in" and the last no "out".
    x.keys.first().spatialIn = QPointF();
    x.keys.last().spatialOut = QPointF();
    return true;
}

bool movePathKey(Clip& c, int index, QPointF pos)
{
    if (!syncPositionKeys(c))
        return false;
    Property& x = c.props[prop::PosX];
    Property& y = c.props[prop::PosY];
    if (index < 0 || index >= x.keys.size())
        return false;
    const Flicks t = x.keys[index].time;
    x.keys[index].value = pos.x();
    const int j = y.keyIndexAt(t);
    if (j >= 0)
        y.keys[j].value = pos.y();
    return true;
}

} // namespace mf
