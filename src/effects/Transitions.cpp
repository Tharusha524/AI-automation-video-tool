#include "Effects.h"

#include "ImageOps.h"

#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mf {

using namespace img;

const QVector<TransitionDef>& transitionRegistry()
{
    static const QVector<TransitionDef> defs = {
        {"dissolve", "Cross Dissolve", "Smooth fade from one clip to the next.", false},
        {"dipblack", "Dip to Black", "Fade out to black, then in.", false},
        {"flash", "Flash (Dip to White)", "Quick bright flash between shots.", false},
        {"zoom", "Zoom", "Zooms into the first clip while the next one appears.", false},
        {"slide", "Slide", "The next clip slides in over the first.", true},
        {"push", "Push", "The next clip pushes the first one out.", true},
        {"wipe", "Wipe", "A soft edge wipes across.", true},
        {"blur", "Blur", "Blurs out and back in to the next clip.", false},
        {"spin", "Spin", "Spins and scales out, next clip spins in.", false},
        {"glitch", "Glitch", "Digital glitch: slices, RGB split and jitter.", false},
        {"lightleak", "Light Leak", "Warm film light leak washes over the cut.", false},
        {"iris", "Iris (Circle)", "The next clip appears through a growing circle.", false},
    };
    return defs;
}

const TransitionDef* findTransition(const QString& id)
{
    for (const TransitionDef& d : transitionRegistry())
        if (d.id == id)
            return &d;
    return nullptr;
}

namespace {
double smooth(double t) { return t * t * (3 - 2 * t); }

QPointF dirVector(Direction d)
{
    switch (d) {
    case Direction::Left: return {-1, 0};
    case Direction::Right: return {1, 0};
    case Direction::Up: return {0, -1};
    case Direction::Down: return {0, 1};
    }
    return {1, 0};
}

QImage blank(const QSize& s)
{
    QImage i(s, QImage::Format_ARGB32_Premultiplied);
    i.fill(Qt::transparent);
    return i;
}
} // namespace

QImage applyTransition(const QString& type, const QImage& aIn, const QImage& bIn, double p, Direction dir,
                       const EffectContext& ctx)
{
    const QSize size = bIn.isNull() ? aIn.size() : bIn.size();
    const QImage a = aIn.isNull() ? blank(size) : ensurePremultiplied(aIn);
    const QImage b = bIn.isNull() ? blank(size) : ensurePremultiplied(bIn);
    p = std::clamp(p, 0.0, 1.0);
    const double e = smooth(p);
    QImage out = blank(size);
    QPainter g(&out);
    g.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const double w = size.width(), h = size.height();

    if (type == QLatin1String("dipblack") || type == QLatin1String("flash")) {
        const bool white = type == QLatin1String("flash");
        // First half: A fades to the colour; second half: colour fades to B.
        if (p < 0.5) {
            g.drawImage(0, 0, a);
            g.setOpacity(smooth(p * 2));
        } else {
            g.drawImage(0, 0, b);
            g.setOpacity(smooth((1 - p) * 2));
        }
        g.fillRect(out.rect(), white ? Qt::white : Qt::black);
    } else if (type == QLatin1String("zoom")) {
        g.save();
        g.translate(w / 2, h / 2);
        g.scale(1 + e * 1.5, 1 + e * 1.5);
        g.translate(-w / 2, -h / 2);
        g.setOpacity(1 - e);
        g.drawImage(0, 0, a);
        g.restore();
        g.save();
        g.translate(w / 2, h / 2);
        g.scale(0.6 + 0.4 * e, 0.6 + 0.4 * e);
        g.translate(-w / 2, -h / 2);
        g.setOpacity(e);
        g.drawImage(0, 0, b);
        g.restore();
    } else if (type == QLatin1String("slide") || type == QLatin1String("push")) {
        const QPointF v = dirVector(dir);
        const QPointF travel(v.x() * w, v.y() * h);
        if (type == QLatin1String("push"))
            g.drawImage(travel * e, a);
        else
            g.drawImage(0, 0, a);
        g.drawImage(travel * e - travel, b);
    } else if (type == QLatin1String("wipe")) {
        g.drawImage(0, 0, a);
        // B revealed behind a soft moving edge.
        QImage masked = b;
        {
            QPainter m(&masked);
            m.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            const QPointF v = dirVector(dir);
            const double len = std::abs(v.x()) * w + std::abs(v.y()) * h;
            const double soft = 0.12 * len;
            const QPointF startPt = v.x() < 0 ? QPointF(w, 0) : v.y() < 0 ? QPointF(0, h) : QPointF(0, 0);
            const double edge = e * (len + soft) - soft;
            QLinearGradient grad(startPt + v * edge, startPt + v * (edge + soft));
            grad.setColorAt(0, QColor(0, 0, 0, 255));
            grad.setColorAt(1, QColor(0, 0, 0, 0));
            m.fillRect(masked.rect(), grad);
        }
        g.drawImage(0, 0, masked);
    } else if (type == QLatin1String("blur")) {
        // Blur peaks in the middle while cross-fading.
        const double radius = std::sin(p * std::numbers::pi) * 40.0 * ctx.scale;
        QImage ab = a, bb = b;
        blur(ab, radius);
        blur(bb, radius);
        g.drawImage(0, 0, ab);
        g.setOpacity(e);
        g.drawImage(0, 0, bb);
    } else if (type == QLatin1String("spin")) {
        auto spinDraw = [&](const QImage& im, double angle, double scale, double opacity) {
            g.save();
            g.translate(w / 2, h / 2);
            g.rotate(angle);
            g.scale(scale, scale);
            g.translate(-w / 2, -h / 2);
            g.setOpacity(opacity);
            g.drawImage(0, 0, im);
            g.restore();
        };
        if (p < 0.5)
            spinDraw(a, 180 * smooth(p * 2), 1 - 0.9 * smooth(p * 2), 1);
        else
            spinDraw(b, -180 * smooth((1 - p) * 2), 1 - 0.9 * smooth((1 - p) * 2), 1);
    } else if (type == QLatin1String("glitch")) {
        const QImage& src = p < 0.5 ? a : b;
        g.drawImage(0, 0, src);
        const double strength = std::sin(p * std::numbers::pi);
        // Horizontal slice displacement (deterministic per frame)
        const int slices = 14;
        for (int i = 0; i < slices; ++i) {
            const quint32 hsh = (quint32(i) * 2654435761u) ^ quint32(ctx.frame * 40503u);
            if ((hsh & 3) == 0)
                continue;
            const int y0 = int(h * i / slices), y1 = int(h * (i + 1) / slices);
            const double off = ((int(hsh >> 8) % 200) - 100) / 100.0 * 0.08 * w * strength;
            g.drawImage(QPointF(off, y0), src, QRectF(0, y0, w, y1 - y0));
        }
        g.end();
        EffectContext c2 = ctx;
        auto param = [&](const QString& k) { return k == QLatin1String("amount") ? 18.0 * strength : 0.0; };
        applyEffect(QStringLiteral("rgbsplit"), out, param, {}, c2);
        return out;
    } else if (type == QLatin1String("lightleak")) {
        g.drawImage(0, 0, a);
        g.setOpacity(e);
        g.drawImage(0, 0, b);
        g.setOpacity(std::sin(p * std::numbers::pi) * 0.9);
        g.setCompositionMode(QPainter::CompositionMode_Screen);
        QRadialGradient leak(QPointF(w * (0.2 + 0.6 * p), h * 0.3), std::max(w, h) * 0.8);
        leak.setColorAt(0, QColor(255, 220, 150));
        leak.setColorAt(0.35, QColor(255, 120, 40, 200));
        leak.setColorAt(1, QColor(120, 20, 0, 0));
        g.fillRect(out.rect(), leak);
    } else if (type == QLatin1String("iris")) {
        g.drawImage(0, 0, a);
        QPainterPath circle;
        const double r = e * std::hypot(w, h) / 2.0;
        circle.addEllipse(QPointF(w / 2, h / 2), r, r);
        g.setClipPath(circle);
        g.drawImage(0, 0, b);
    } else { // dissolve (default)
        g.drawImage(0, 0, a);
        g.setOpacity(p);
        g.drawImage(0, 0, b);
    }
    return out;
}

} // namespace mf
