#pragma once
// Keyframe animation.
//
// A Property holds either a static value or a list of keyframes. Each
// keyframe stores the easing of the segment that *leaves* it (towards the
// next keyframe). Easing is a cubic Bezier in normalised time/value space,
// the same model as CSS cubic-bezier(): (0,0) -> (x1,y1) -> (x2,y2) -> (1,1).
// y values outside 0..1 give overshoot ("back" easing).
//
// Keyframe times are in the clip's *source* time (clip-local time +
// sourceIn), so trimming or moving a clip never shifts its animation
// relative to its content.

#include "Flicks.h"

#include <QJsonObject>
#include <QMap>
#include <QPointF>
#include <QString>
#include <QVector>

namespace mf {

struct Easing {
    enum class Type { Linear = 0, Hold = 1, Bezier = 2 };
    Type type = Type::Linear;
    double x1 = 0.0, y1 = 0.0, x2 = 1.0, y2 = 1.0;

    static Easing linear() { return {}; }
    static Easing hold() { return {Type::Hold, 0, 0, 1, 1}; }
    static Easing bezier(double x1, double y1, double x2, double y2) { return {Type::Bezier, x1, y1, x2, y2}; }
    static Easing easeIn() { return bezier(0.42, 0.0, 1.0, 1.0); }
    static Easing easeOut() { return bezier(0.0, 0.0, 0.58, 1.0); }
    static Easing easeInOut() { return bezier(0.42, 0.0, 0.58, 1.0); }
    static Easing backOut() { return bezier(0.34, 1.56, 0.64, 1.0); }
    static Easing expoOut() { return bezier(0.16, 1.0, 0.3, 1.0); }

    // Progress (usually 0..1, may overshoot) for normalised time u in 0..1.
    double apply(double u) const;
    QString name() const;

    friend bool operator==(const Easing&, const Easing&) = default;
};

struct Keyframe {
    Flicks time = 0; // source time
    double value = 0.0;
    Easing out;      // easing towards the next keyframe
    // Motion paths (only on position X keys): bezier handles of the movement
    // path at this key, relative to the key's position (0,0 = straight).
    QPointF spatialIn, spatialOut;

    friend bool operator==(const Keyframe&, const Keyframe&) = default;
};

struct Property {
    double value = 0.0;       // used when there are no keyframes
    QVector<Keyframe> keys;   // sorted by time

    bool animated() const { return !keys.isEmpty(); }
    double valueAt(Flicks t) const;
    // Sets a keyframe (replacing one at the same time, keeping its easing).
    void setKey(Flicks t, double v);
    bool removeKeyAt(Flicks t);
    int keyIndexAt(Flicks t, Flicks tolerance = 0) const;

    friend bool operator==(const Property&, const Property&) = default;
};

using PropertyMap = QMap<QString, Property>;

// Property names and their defaults.
namespace prop {
inline const QString AnchorX = QStringLiteral("anchor.x");   // px, relative to content centre
inline const QString AnchorY = QStringLiteral("anchor.y");
inline const QString PosX = QStringLiteral("position.x");    // px, relative to canvas centre
inline const QString PosY = QStringLiteral("position.y");
inline const QString ScaleX = QStringLiteral("scale.x");     // percent
inline const QString ScaleY = QStringLiteral("scale.y");
inline const QString Rotation = QStringLiteral("rotation");  // degrees, clockwise
inline const QString Opacity = QStringLiteral("opacity");    // percent
inline const QString CropL = QStringLiteral("crop.left");    // percent of the content
inline const QString CropR = QStringLiteral("crop.right");
inline const QString CropT = QStringLiteral("crop.top");
inline const QString CropB = QStringLiteral("crop.bottom");
inline const QString Tracking = QStringLiteral("text.tracking"); // px between characters
inline const QString TrimStart = QStringLiteral("shape.trimStart"); // percent of the outline
inline const QString TrimEnd = QStringLiteral("shape.trimEnd");
inline const QString PosZ = QStringLiteral("position.z");     // depth in px (3D layers); + = farther away
inline const QString CamX = QStringLiteral("camera.x");       // camera pan (px)
inline const QString CamY = QStringLiteral("camera.y");
inline const QString CamZ = QStringLiteral("camera.z");       // dolly: + moves the camera forward
inline const QString CamZoom = QStringLiteral("camera.zoom"); // distance to the z = 0 plane (px)
inline const QString CamFocus = QStringLiteral("camera.focus");       // focus distance (px)
inline const QString CamAperture = QStringLiteral("camera.aperture"); // depth-of-field blur (0 = off)
// Audio clips (Phase 8)
inline const QString PathOffset = QStringLiteral("text.pathOffset"); // px along the text path
// Speed ramp (time remap): keyframe time = offset from the clip start
// (timeline time), value = source position in seconds. The slope between
// keys is the playback speed. Overrides the clip's constant speed.
inline const QString TimeRemap = QStringLiteral("time.remap");
inline const QString AutoOrient = QStringLiteral("motion.orient"); // 1 = rotate along the motion path
inline const QString Volume = QStringLiteral("audio.volume");   // dB, 0 = unchanged (keyframeable)
inline const QString Pan = QStringLiteral("audio.pan");         // -100 (left) .. 100 (right)
inline const QString FadeIn = QStringLiteral("audio.fadeIn");   // seconds
inline const QString FadeOut = QStringLiteral("audio.fadeOut"); // seconds
// Audio effects (static per clip; applied before volume and fades)
inline const QString LowCut = QStringLiteral("audio.lowCut");   // Hz, 0 = off (removes rumble / wind)
inline const QString EqLow = QStringLiteral("audio.eqLow");     // dB, low shelf at 120 Hz
inline const QString EqMid = QStringLiteral("audio.eqMid");     // dB, bell at 1.5 kHz
inline const QString EqHigh = QStringLiteral("audio.eqHigh");   // dB, high shelf at 6 kHz
inline const QString Compressor = QStringLiteral("audio.comp"); // 0..100 %: evens out loud and quiet parts
inline const QString KeepPitch = QStringLiteral("audio.keepPitch"); // 1 = speed changes keep the pitch (default), 0 = like tape

double defaultValue(const QString& name);
QString displayName(const QString& name);
} // namespace prop

double propertyValue(const PropertyMap& props, const QString& name, Flicks sourceTime);

QJsonObject propertiesToJson(const PropertyMap& props);
PropertyMap propertiesFromJson(const QJsonObject& obj);

} // namespace mf
