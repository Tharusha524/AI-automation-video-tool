#include "Reframe.h"

#include "Animation.h"

#include <algorithm>
#include <cmath>

namespace mf {

namespace {

double median3(double a, double b, double c) { return std::max(std::min(a, b), std::min(std::max(a, b), c)); }

} // namespace

bool followFace(Clip& c, const ClipAnalysis& a, QSizeF native, QSizeF canvas, double scalePercent, const FollowOptions& o)
{
    if (native.isEmpty() || canvas.isEmpty() || scalePercent <= 0)
        return false;
    const QSizeF fit = native.scaled(canvas, Qt::KeepAspectRatio); // content size at 100 %
    const double s = scalePercent / 100.0;
    // How far the anchor may go each way (content pixels at 100 %), and the visible size.
    const double roomX = std::max(0.0, (fit.width() * s - canvas.width()) / (2 * s));
    const double roomY = std::max(0.0, (fit.height() * s - canvas.height()) / (2 * s));
    if (roomX < 0.5 && roomY < 0.5)
        return false;
    const double visW = canvas.width() / s, visH = canvas.height() / s;

    // The faces in this part (a little before and after too, for the start).
    const Flicks from = c.sourceIn, to = c.sourceIn + c.duration, margin = kFlicksPerSecond * 3 / 2;
    struct Sample {
        Flicks t;
        double x, y;
    };
    QVector<Sample> raw;
    for (const FrameFaces& f : a.faces)
        if (f.count > 0 && f.time >= from - margin && f.time <= to + margin && !f.main.isEmpty())
            raw.push_back({f.time, std::clamp((f.main.center().x() - 0.5) * fit.width(), -roomX, roomX),
                           std::clamp((f.main.center().y() - 0.5) * fit.height(), -roomY, roomY)});
    if (raw.isEmpty())
        return false;
    std::sort(raw.begin(), raw.end(), [](const Sample& p, const Sample& q) { return p.t < q.t; });
    // A face seen for a moment somewhere else is not followed (median of three).
    QVector<Sample> smooth = raw;
    for (int i = 1; i + 1 < raw.size(); ++i) {
        smooth[i].x = median3(raw[i - 1].x, raw[i].x, raw[i + 1].x);
        smooth[i].y = median3(raw[i - 1].y, raw[i].y, raw[i + 1].y);
    }

    // The start: where the face is when the part begins.
    auto at = [&](Flicks t) {
        const Sample* best = &smooth.front();
        for (const Sample& p : smooth)
            if (std::llabs(p.t - t) < std::llabs(best->t - t))
                best = &p;
        return *best;
    };
    const Sample first = at(from);
    double x = first.x, y = first.y;
    Property px, py;
    px.value = x;
    py.value = y;
    QVector<Keyframe> kx, ky;
    auto key = [](QVector<Keyframe>& keys, Flicks t, double v, Easing e) {
        Keyframe k;
        k.time = t;
        k.value = v;
        k.out = e;
        keys.push_back(k);
    };
    key(kx, from, x, Easing::linear());
    key(ky, from, y, Easing::linear());
    Flicks free = from; // the camera is still from here on
    for (const Sample& p : smooth) {
        if (p.t <= free || p.t > to)
            continue;
        const double dx = p.x - x, dy = p.y - y;
        if (std::abs(dx) <= o.deadZone * visW && std::abs(dy) <= o.deadZone * visH)
            continue;
        // A move: starts a little before the face got there, takes longer for longer moves.
        const double dist = std::max(std::abs(dx) / visW, std::abs(dy) / visH);
        const Flicks move = Flicks(std::clamp(o.minMove + dist * 1.2, o.minMove, o.maxMove) * kFlicksPerSecond);
        const Flicks start = std::max(free, p.t - move / 2);
        if (start > kx.last().time) {
            key(kx, start, x, Easing::easeInOut());
            key(ky, start, y, Easing::easeInOut());
        } else {
            kx.last().out = ky.last().out = Easing::easeInOut();
        }
        x = p.x;
        y = p.y;
        key(kx, start + move, x, Easing::linear());
        key(ky, start + move, y, Easing::linear());
        free = start + move;
    }
    if (kx.size() > 1) {
        px.keys = kx;
        py.keys = ky;
    }
    c.props[prop::AnchorX] = px;
    c.props[prop::AnchorY] = py;
    return true;
}

} // namespace mf
