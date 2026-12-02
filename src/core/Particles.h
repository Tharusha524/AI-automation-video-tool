#pragma once
// Particle layers (confetti, snow, sparks, embers, dust...).
//
// The simulation is stateless: every particle's position at time t is
// computed in closed form from its (deterministic, seeded) birth values, so
// scrubbing, reverse playback and export always give identical frames and
// nothing has to be simulated from the start.

#include "Flicks.h"

#include <QJsonObject>
#include <QPointF>
#include <QString>
#include <QVector>

namespace mf {

struct ParticleStyle {
    enum class Shape { Circle = 0, Square, Confetti, Star, Streak, Glow, Ring };
    enum class Emitter { Point = 0, Line, Rect, Circle };

    QString preset;               // id of the preset it started from (informational)
    Shape shape = Shape::Glow;
    Emitter emitter = Emitter::Line;
    double originX = 0, originY = 0;      // emitter centre (px, relative to the layer centre)
    double emitterWidth = 1920, emitterHeight = 0;
    double rate = 40;             // particles per second
    int burst = 0;                // extra particles released at the start
    double life = 3, lifeVar = 0.3;       // seconds, +/- fraction
    double speed = 200, speedVar = 0.3;   // px/s, +/- fraction
    double direction = 90, spread = 20;   // degrees: 0 = right, 90 = down
    double gravity = 0;           // px/s^2 (positive = down)
    double drag = 0;              // 1/s (air resistance)
    double size = 12, sizeVar = 0.5;      // px, +/- fraction
    double sizeEnd = 1.0;         // size multiplier at the end of life
    double opacity = 100, opacityEnd = 0; // percent over life
    double spin = 0, spinVar = 1; // degrees/s, +/- fraction (random direction)
    double wobble = 0, wobbleFreq = 1;    // sideways sway (px, Hz)
    QVector<quint32> colors{0xFFFFFFFF};
    bool additive = false;        // glowing light (adds brightness)
    bool prewarm = false;         // already full at the first frame
    int seed = 1;

    QJsonObject toJson() const;
    static ParticleStyle fromJson(const QJsonObject& o);
    static QString shapeName(Shape s);
    static QString emitterName(Emitter e);
    friend bool operator==(const ParticleStyle&, const ParticleStyle&) = default;
};

struct ParticlePreset {
    QString id;
    QString name;
    QString description;
    ParticleStyle style; // designed for a 1920x1080 canvas
};
const QVector<ParticlePreset>& particlePresets();
// Preset scaled to a canvas (positions, sizes, speeds).
ParticleStyle particlePreset(const QString& id, double canvasWidth, double canvasHeight, bool* ok = nullptr);

struct Particle {
    QPointF pos;            // layer coordinates
    QPointF velocity;       // px/s (streak direction)
    double size = 0;        // px
    double opacity = 0;     // 0..1
    double angle = 0;       // degrees
    quint32 color = 0xFFFFFFFF;
    int index = 0;          // stable id
};

// Live particles at `seconds` since the layer started.
QVector<Particle> simulateParticles(const ParticleStyle& s, double seconds);

// Upper bound of simultaneously live particles (rate x life + burst).
int maxLiveParticles(const ParticleStyle& s);
inline constexpr int kMaxParticles = 5000;

} // namespace mf
