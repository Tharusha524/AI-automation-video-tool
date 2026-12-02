#include "Particles.h"

#include "LayerContent.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mf {

namespace {

constexpr double kPi = std::numbers::pi;

// Deterministic random number in [0, 1) for (seed, particle, channel).
double rnd(int seed, int index, int channel)
{
    quint64 x = quint64(quint32(seed)) * 0x9E3779B97F4A7C15ull ^ quint64(quint32(index)) * 0xBF58476D1CE4E5B9ull ^
                quint64(quint32(channel)) * 0x94D049BB133111EBull;
    x ^= x >> 31;
    x *= 0xD6E8FEB86659FD93ull;
    x ^= x >> 32;
    x *= 0xD6E8FEB86659FD93ull;
    x ^= x >> 32;
    return double(x >> 11) * (1.0 / 9007199254740992.0);
}

double vary(double base, double fraction, double u) { return base * (1.0 + (u - 0.5) * 2.0 * fraction); }

QJsonArray colorsJson(const QVector<quint32>& c)
{
    QJsonArray a;
    for (quint32 v : c)
        a.append(colorToString(v));
    return a;
}

} // namespace

QJsonObject ParticleStyle::toJson() const
{
    return {{"preset", preset},       {"shape", int(shape)},        {"emitter", int(emitter)},
            {"originX", originX},     {"originY", originY},         {"emitterWidth", emitterWidth},
            {"emitterHeight", emitterHeight}, {"rate", rate},       {"burst", burst},
            {"life", life},           {"lifeVar", lifeVar},         {"speed", speed},
            {"speedVar", speedVar},   {"direction", direction},     {"spread", spread},
            {"gravity", gravity},     {"drag", drag},               {"size", size},
            {"sizeVar", sizeVar},     {"sizeEnd", sizeEnd},         {"opacity", opacity},
            {"opacityEnd", opacityEnd}, {"spin", spin},             {"spinVar", spinVar},
            {"wobble", wobble},       {"wobbleFreq", wobbleFreq},   {"colors", colorsJson(colors)},
            {"additive", additive},   {"prewarm", prewarm},         {"seed", seed}};
}

ParticleStyle ParticleStyle::fromJson(const QJsonObject& o)
{
    ParticleStyle s;
    auto d = [&](const char* k, double def, double lo, double hi) { return std::clamp(o.value(k).toDouble(def), lo, hi); };
    s.preset = o.value("preset").toString();
    s.shape = Shape(std::clamp(o.value("shape").toInt(int(s.shape)), 0, int(Shape::Ring)));
    s.emitter = Emitter(std::clamp(o.value("emitter").toInt(int(s.emitter)), 0, int(Emitter::Circle)));
    s.originX = d("originX", 0, -1e5, 1e5);
    s.originY = d("originY", 0, -1e5, 1e5);
    s.emitterWidth = d("emitterWidth", s.emitterWidth, 0, 1e5);
    s.emitterHeight = d("emitterHeight", s.emitterHeight, 0, 1e5);
    s.rate = d("rate", s.rate, 0, 2000);
    s.burst = std::clamp(o.value("burst").toInt(0), 0, kMaxParticles);
    s.life = d("life", s.life, 0.05, 60);
    s.lifeVar = d("lifeVar", s.lifeVar, 0, 0.95);
    s.speed = d("speed", s.speed, 0, 20000);
    s.speedVar = d("speedVar", s.speedVar, 0, 1);
    s.direction = d("direction", s.direction, -3600, 3600);
    s.spread = d("spread", s.spread, 0, 360);
    s.gravity = d("gravity", 0, -20000, 20000);
    s.drag = d("drag", 0, 0, 50);
    s.size = d("size", s.size, 0.1, 2000);
    s.sizeVar = d("sizeVar", s.sizeVar, 0, 0.95);
    s.sizeEnd = d("sizeEnd", s.sizeEnd, 0, 20);
    s.opacity = d("opacity", s.opacity, 0, 100);
    s.opacityEnd = d("opacityEnd", s.opacityEnd, 0, 100);
    s.spin = d("spin", 0, -36000, 36000);
    s.spinVar = d("spinVar", s.spinVar, 0, 1);
    s.wobble = d("wobble", 0, 0, 5000);
    s.wobbleFreq = d("wobbleFreq", s.wobbleFreq, 0, 50);
    if (o.contains("colors")) {
        s.colors.clear();
        for (const QJsonValue& v : o.value("colors").toArray())
            s.colors.push_back(colorFromString(v.toString(), 0xFFFFFFFF));
    }
    if (s.colors.isEmpty())
        s.colors = {0xFFFFFFFF};
    s.additive = o.value("additive").toBool();
    s.prewarm = o.value("prewarm").toBool();
    s.seed = o.value("seed").toInt(1);
    return s;
}

QString ParticleStyle::shapeName(Shape s)
{
    switch (s) {
    case Shape::Circle: return QStringLiteral("Circle");
    case Shape::Square: return QStringLiteral("Square");
    case Shape::Confetti: return QStringLiteral("Confetti");
    case Shape::Star: return QStringLiteral("Star");
    case Shape::Streak: return QStringLiteral("Streak");
    case Shape::Glow: return QStringLiteral("Soft glow");
    case Shape::Ring: return QStringLiteral("Ring");
    }
    return {};
}

QString ParticleStyle::emitterName(Emitter e)
{
    switch (e) {
    case Emitter::Point: return QStringLiteral("Point");
    case Emitter::Line: return QStringLiteral("Line");
    case Emitter::Rect: return QStringLiteral("Area");
    case Emitter::Circle: return QStringLiteral("Circle");
    }
    return {};
}

const QVector<ParticlePreset>& particlePresets()
{
    static const QVector<ParticlePreset> list = [] {
        QVector<ParticlePreset> v;
        auto add = [&](const char* id, const char* name, const char* desc, auto setup) {
            ParticlePreset p;
            p.id = id;
            p.name = name;
            p.description = desc;
            p.style.preset = id;
            setup(p.style);
            v.push_back(p);
        };
        using S = ParticleStyle::Shape;
        using E = ParticleStyle::Emitter;
        add("confetti", "Confetti", "Colourful paper pieces flutter down from the top.", [](ParticleStyle& s) {
            s.shape = S::Confetti; s.emitter = E::Line; s.originY = -600; s.emitterWidth = 2100;
            s.rate = 70; s.life = 4.5; s.speed = 160; s.speedVar = 0.5; s.direction = 90; s.spread = 30;
            s.gravity = 140; s.drag = 0.7; s.size = 20; s.sizeVar = 0.4; s.opacity = 100; s.opacityEnd = 90;
            s.spin = 400; s.wobble = 40; s.wobbleFreq = 0.8; s.prewarm = true;
            s.colors = {0xFFFF4D6D, 0xFFFFD166, 0xFF06D6A0, 0xFF118AB2, 0xFFF8F9FA, 0xFFB388FF};
        });
        add("snow", "Snow", "Soft snowflakes drifting down.", [](ParticleStyle& s) {
            s.shape = S::Glow; s.emitter = E::Line; s.originY = -580; s.emitterWidth = 2100;
            s.rate = 45; s.life = 9; s.speed = 70; s.speedVar = 0.4; s.direction = 92; s.spread = 15;
            s.size = 10; s.sizeVar = 0.6; s.opacity = 90; s.opacityEnd = 70; s.wobble = 35; s.wobbleFreq = 0.3;
            s.prewarm = true; s.colors = {0xFFFFFFFF};
        });
        add("sparks", "Sparks", "Hot sparks fountain up and fall (glowing).", [](ParticleStyle& s) {
            s.shape = S::Streak; s.emitter = E::Point; s.originY = 300;
            s.rate = 140; s.life = 1.4; s.lifeVar = 0.4; s.speed = 750; s.speedVar = 0.5; s.direction = -90; s.spread = 70;
            s.gravity = 1100; s.drag = 0.6; s.size = 5; s.sizeVar = 0.4; s.opacity = 100; s.opacityEnd = 0;
            s.additive = true; s.colors = {0xFFFFF3B0, 0xFFFFB347, 0xFFFF7A00};
        });
        add("embers", "Embers", "Glowing embers rising slowly, like a campfire.", [](ParticleStyle& s) {
            s.shape = S::Glow; s.emitter = E::Line; s.originY = 560; s.emitterWidth = 1800;
            s.rate = 30; s.life = 5; s.speed = 110; s.speedVar = 0.5; s.direction = -90; s.spread = 25;
            s.gravity = -15; s.size = 22; s.sizeVar = 0.6; s.sizeEnd = 0.4; s.opacity = 100; s.opacityEnd = 0;
            s.wobble = 30; s.wobbleFreq = 0.5; s.additive = true; s.prewarm = true;
            s.colors = {0xFFFF9F1C, 0xFFFF5400, 0xFFFFD166};
        });
        add("dust", "Bokeh Dust", "Large soft light circles drifting: dreamy background.", [](ParticleStyle& s) {
            s.shape = S::Glow; s.emitter = E::Rect; s.emitterWidth = 2000; s.emitterHeight = 1150;
            s.rate = 7; s.life = 8; s.speed = 18; s.direction = 0; s.spread = 360; s.size = 80; s.sizeVar = 0.7;
            s.opacity = 45; s.opacityEnd = 0; s.additive = true; s.prewarm = true;
            s.colors = {0xFFFFE8C2, 0xFFC2E2FF, 0xFFFFC2E8};
        });
        add("burst", "Burst", "A one-off explosion of glowing particles (great on a beat).", [](ParticleStyle& s) {
            s.shape = S::Glow; s.emitter = E::Point; s.rate = 0; s.burst = 180;
            s.life = 1.8; s.lifeVar = 0.4; s.speed = 900; s.speedVar = 0.6; s.direction = 0; s.spread = 360;
            s.drag = 2.8; s.gravity = 150; s.size = 14; s.sizeVar = 0.5; s.sizeEnd = 0.2;
            s.opacity = 100; s.opacityEnd = 0; s.additive = true; s.colors = {0xFFFFFFFF, 0xFFFFD166, 0xFF7FDBFF};
        });
        add("rain", "Rain", "Fast rain streaks.", [](ParticleStyle& s) {
            s.shape = S::Streak; s.emitter = E::Line; s.originX = -150; s.originY = -600; s.emitterWidth = 2400;
            s.rate = 240; s.life = 1.1; s.lifeVar = 0.1; s.speed = 1500; s.speedVar = 0.15; s.direction = 100; s.spread = 2;
            s.size = 2; s.sizeVar = 0.3; s.opacity = 55; s.opacityEnd = 55; s.prewarm = true; s.colors = {0xFFAFC8E8};
        });
        add("bubbles", "Bubbles", "Bubbles rising and swaying.", [](ParticleStyle& s) {
            s.shape = S::Ring; s.emitter = E::Line; s.originY = 580; s.emitterWidth = 1800;
            s.rate = 10; s.life = 7; s.speed = 90; s.speedVar = 0.4; s.direction = -90; s.spread = 8;
            s.size = 34; s.sizeVar = 0.6; s.opacity = 75; s.opacityEnd = 30; s.wobble = 35; s.wobbleFreq = 0.4;
            s.prewarm = true; s.colors = {0xFFFFFFFF, 0xFFBDE0FE};
        });
        add("stars", "Twinkling Stars", "Little stars appearing and fading everywhere.", [](ParticleStyle& s) {
            s.shape = S::Star; s.emitter = E::Rect; s.emitterWidth = 1920; s.emitterHeight = 1080;
            s.rate = 22; s.life = 2.2; s.speed = 0; s.size = 30; s.sizeVar = 0.5; s.sizeEnd = 0.2;
            s.opacity = 100; s.opacityEnd = 0; s.spin = 40; s.additive = true; s.prewarm = true;
            s.colors = {0xFFFFFFFF, 0xFFFFE08A};
        });
        return v;
    }();
    return list;
}

ParticleStyle particlePreset(const QString& id, double canvasWidth, double canvasHeight, bool* ok)
{
    for (const ParticlePreset& p : particlePresets())
        if (p.id == id) {
            ParticleStyle s = p.style;
            // Positions/extent follow the canvas shape; sizes and speeds follow its scale.
            const double kx = canvasWidth / 1920.0, ky = canvasHeight / 1080.0, k = std::min(kx, ky);
            s.originX *= kx;
            s.originY *= ky;
            s.emitterWidth *= kx;
            s.emitterHeight *= ky;
            s.rate *= std::max(0.3, kx); // keep density across wide/narrow canvases
            s.speed *= k;
            s.gravity *= k;
            s.size *= k;
            s.wobble *= k;
            if (ok) *ok = true;
            return s;
        }
    if (ok) *ok = false;
    return {};
}

int maxLiveParticles(const ParticleStyle& s)
{
    return int(std::ceil(s.rate * s.life * (1.0 + s.lifeVar))) + s.burst;
}

QVector<Particle> simulateParticles(const ParticleStyle& s, double t)
{
    QVector<Particle> out;
    const double maxLife = s.life * (1.0 + s.lifeVar);
    const double tt = s.prewarm ? t + maxLife : t; // prewarm: as if it had been running already
    auto particleAt = [&](int index, double birth) {
        const double age = tt - birth;
        if (age < 0)
            return;
        const double life = vary(s.life, s.lifeVar, rnd(s.seed, index, 0));
        if (age > life)
            return;
        // Emitter position.
        const double u1 = rnd(s.seed, index, 1), u2 = rnd(s.seed, index, 2);
        QPointF p0(s.originX, s.originY);
        switch (s.emitter) {
        case ParticleStyle::Emitter::Point: break;
        case ParticleStyle::Emitter::Line: p0 += QPointF((u1 - 0.5) * s.emitterWidth, 0); break;
        case ParticleStyle::Emitter::Rect:
            p0 += QPointF((u1 - 0.5) * s.emitterWidth, (u2 - 0.5) * s.emitterHeight);
            break;
        case ParticleStyle::Emitter::Circle: {
            const double a = u1 * 2 * kPi;
            p0 += QPointF(std::cos(a), std::sin(a)) * (s.emitterWidth / 2);
            break;
        }
        }
        // Launch velocity.
        const double dir = (s.direction + (rnd(s.seed, index, 3) - 0.5) * s.spread) * kPi / 180.0;
        const double speed = std::max(0.0, vary(s.speed, s.speedVar, rnd(s.seed, index, 4)));
        const double vx0 = std::cos(dir) * speed, vy0 = std::sin(dir) * speed;
        // Closed-form motion with linear drag k and gravity g (down).
        const double k = s.drag, g = s.gravity;
        double x, y, vx, vy;
        if (k > 1e-6) {
            const double e = std::exp(-k * age);
            const double f = (1.0 - e) / k;
            x = p0.x() + vx0 * f;
            y = p0.y() + vy0 * f + g * (age - f) / k;
            vx = vx0 * e;
            vy = vy0 * e + g * f;
        } else {
            x = p0.x() + vx0 * age;
            y = p0.y() + vy0 * age + 0.5 * g * age * age;
            vx = vx0;
            vy = vy0 + g * age;
        }
        if (s.wobble > 0) {
            const double w = s.wobble * std::sin(2 * kPi * s.wobbleFreq * age + rnd(s.seed, index, 5) * 2 * kPi);
            x += -std::sin(dir) * w;
            y += std::cos(dir) * w;
        }
        const double f = std::clamp(age / life, 0.0, 1.0);
        Particle p;
        p.index = index;
        p.pos = QPointF(x, y);
        p.velocity = QPointF(vx, vy);
        p.size = std::max(0.0, vary(s.size, s.sizeVar, rnd(s.seed, index, 6)) * (1.0 + (s.sizeEnd - 1.0) * f));
        const double fadeIn = std::clamp(age / std::min(0.15, life * 0.2), 0.0, 1.0);
        p.opacity = std::clamp((s.opacity + (s.opacityEnd - s.opacity) * f) / 100.0, 0.0, 1.0) * fadeIn;
        const double spin = vary(s.spin, s.spinVar, rnd(s.seed, index, 7)) * (rnd(s.seed, index, 8) < 0.5 ? -1 : 1);
        p.angle = rnd(s.seed, index, 9) * 360.0 + spin * age;
        p.color = s.colors[int(rnd(s.seed, index, 10) * s.colors.size()) % s.colors.size()];
        if (p.opacity > 0.002 && p.size > 0.05)
            out.push_back(p);
    };
    // Burst particles: released together at the start (ids below 0).
    for (int i = 0; i < std::min(s.burst, kMaxParticles); ++i)
        particleAt(-1 - i, (s.prewarm ? maxLife : 0.0) + rnd(s.seed, -1 - i, 11) * 0.03);
    // Continuous emission: particle i is born at i / rate.
    if (s.rate > 0) {
        const qint64 first = std::max<qint64>(0, qint64(std::floor((tt - maxLife) * s.rate)));
        const qint64 last = qint64(std::floor(tt * s.rate));
        const qint64 cap = std::min<qint64>(last - first + 1, kMaxParticles);
        for (qint64 i = last - cap + 1; i <= last; ++i)
            particleAt(int(i), double(i) / s.rate);
    }
    return out;
}

} // namespace mf
