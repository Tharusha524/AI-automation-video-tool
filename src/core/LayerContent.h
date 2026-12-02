#pragma once
// Content of generated layers (text, shapes, solid colours). Stored in the
// clip as JSON so new options can be added without changing the file format.
// Colours are 0xAARRGGBB (no GUI dependency in the core module).

#include "Animation.h"

#include <QJsonObject>
#include <QPointF>
#include <QString>

namespace mf {

enum class ClipKind { Media = 0, Text = 1, Shape = 2, Solid = 3, Adjustment = 4, Camera = 5, Particles = 6 };

QString clipKindName(ClipKind k);

// Per-character / per-word / per-line text animation ("animator").
struct TextAnimation {
    enum class Type { None = 0, Fade, SlideUp, SlideDown, Pop, Typewriter, Tracking, Scramble, Glitch };
    enum class Unit { Character = 0, Word, Line };
    enum class Order { Forward = 0, Backward, FromCentre, Random };

    Type type = Type::None;
    Unit unit = Unit::Character;
    Order order = Order::Forward;
    double duration = 0.5;  // seconds each unit takes
    double stagger = 0.04;  // seconds between consecutive units
    Easing easing = Easing::easeOut();

    // Seconds from the first unit starting to the last unit finishing.
    double totalSeconds(int units) const { return duration + stagger * std::max(0, units - 1); }

    QJsonObject toJson() const;
    static TextAnimation fromJson(const QJsonObject& o);
    static QString typeName(Type t);
    friend bool operator==(const TextAnimation&, const TextAnimation&) = default;
};

struct TextStyle {
    QString text = QStringLiteral("Your Title");
    QString family = QStringLiteral("Segoe UI");
    double size = 120.0;          // pixels (canvas)
    int weight = 700;             // 100..900
    bool italic = false;
    quint32 fill = 0xFFFFFFFF;
    quint32 stroke = 0x00000000;
    double strokeWidth = 0.0;
    double lineSpacing = 1.15;    // multiple of the font size
    int align = 1;                // 0 left, 1 centre, 2 right
    // Gradient fill: active when fill2 is not transparent.
    quint32 fill2 = 0x00000000;
    double gradientAngle = 90.0;  // degrees: 90 = top to bottom
    // Text on a path: 0 straight, 1 arc, 2 wave.
    int pathType = 0;
    double pathRadius = 700.0;    // arc: + arches up, - curves like a smile
    double waveAmplitude = 40.0;  // wave (px)
    double waveLength = 500.0;    // wave (px)
    TextAnimation in;             // plays at the start of the clip
    TextAnimation out;            // plays at the end of the clip

    QJsonObject toJson() const;
    static TextStyle fromJson(const QJsonObject& o);
    friend bool operator==(const TextStyle&, const TextStyle&) = default;
};

struct ShapeStyle {
    enum class Type { Rectangle = 0, Ellipse, Polygon, Star };
    Type type = Type::Rectangle;
    double width = 600.0;
    double height = 300.0;
    double corner = 0.0;          // rectangle corner radius (px)
    int points = 5;               // polygon sides / star points
    double innerRatio = 0.45;     // star inner radius / outer radius
    quint32 fill = 0xFF3D8BFD;
    quint32 stroke = 0x00000000;
    double strokeWidth = 0.0;

    QJsonObject toJson() const;
    static ShapeStyle fromJson(const QJsonObject& o);
    static QString typeName(Type t);
    friend bool operator==(const ShapeStyle&, const ShapeStyle&) = default;
};

struct SolidStyle {
    quint32 color = 0xFF202020;
    QJsonObject toJson() const;
    static SolidStyle fromJson(const QJsonObject& o);
};

// ------------------------------------------------------- compositing
// How a layer is combined with what's below it. Stored as clip.look (JSON).
// Animatable numbers (effect parameters, mask geometry, depth, camera) are
// clip properties so they get keyframes like everything else.

struct EffectRef {
    QString uid;
    QString type;            // effect id (see the effects library)
    bool enabled = true;
    QJsonObject settings;    // colours, LUT file, choices
    friend bool operator==(const EffectRef&, const EffectRef&) = default;
};

struct MaskPoint {
    QPointF p;            // layer content coordinates (relative to the content centre)
    QPointF in, out;      // bezier handles, relative to p (0,0 = sharp corner)
    friend bool operator==(const MaskPoint&, const MaskPoint&) = default;
};

struct MaskRef {
    enum class Shape { Rectangle = 0, Ellipse, Path };
    enum class Mode { Add = 0, Subtract, Intersect };
    QString uid;
    Shape shape = Shape::Rectangle;
    Mode mode = Mode::Add;
    bool invert = false;
    QVector<MaskPoint> points; // Shape::Path (closed); drawn with the pen tool
    friend bool operator==(const MaskRef&, const MaskRef&) = default;
};

struct TransitionRef {
    QString type;            // empty = none
    Flicks duration = 0;
    int direction = 1;       // 0 left, 1 right, 2 up, 3 down
    bool active() const { return !type.isEmpty() && duration > 0; }
    friend bool operator==(const TransitionRef&, const TransitionRef&) = default;
};

enum class BlendMode {
    Normal = 0, Add, Multiply, Screen, Overlay, Darken, Lighten, Difference, SoftLight, HardLight,
    ColorDodge, ColorBurn, Exclusion
};
QString blendModeName(BlendMode m);

enum class MatteMode { None = 0, Alpha, AlphaInverted, Luma, LumaInverted };
QString matteModeName(MatteMode m);

struct LayerLook {
    BlendMode blend = BlendMode::Normal;
    QVector<EffectRef> effects;  // applied in order
    QVector<MaskRef> masks;      // in layer content coordinates
    MatteMode matte = MatteMode::None; // uses the layer directly above as a matte
    TransitionRef in;            // at the clip start (from the previous adjacent clip, or from nothing)
    TransitionRef out;           // at the clip end (to nothing, unless the next adjacent clip has an "in")
    bool motionBlur = false;
    bool is3D = false;           // placed in depth for the 2.5D camera

    QJsonObject toJson() const;
    static LayerLook fromJson(const QJsonObject& o);
    friend bool operator==(const LayerLook&, const LayerLook&) = default;
};

QString maskPropertyName(const QString& uid, const QString& key); // x, y, w, h, rotation, feather, opacity

QString colorToString(quint32 argb);
quint32 colorFromString(const QString& s, quint32 fallback);

} // namespace mf
