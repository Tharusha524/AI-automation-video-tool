#include "Animation.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace mf {

namespace {
// Coordinate of a 1-D cubic Bezier with endpoints 0 and 1.
double bez(double p1, double p2, double s)
{
    const double r = 1.0 - s;
    return 3 * r * r * s * p1 + 3 * r * s * s * p2 + s * s * s;
}
double bezDeriv(double p1, double p2, double s)
{
    const double r = 1.0 - s;
    return 3 * r * r * p1 + 6 * r * s * (p2 - p1) + 3 * s * s * (1.0 - p2);
}
} // namespace

double Easing::apply(double u) const
{
    u = std::clamp(u, 0.0, 1.0);
    switch (type) {
    case Type::Linear: return u;
    case Type::Hold: return u >= 1.0 ? 1.0 : 0.0;
    case Type::Bezier: break;
    }
    // Solve x(s) = u for s. x1,x2 are clamped to 0..1, so x(s) is monotonic:
    // Newton's method with a bisection fallback always converges.
    const double cx1 = std::clamp(x1, 0.0, 1.0);
    const double cx2 = std::clamp(x2, 0.0, 1.0);
    double s = u;
    for (int i = 0; i < 8; ++i) {
        const double err = bez(cx1, cx2, s) - u;
        if (std::abs(err) < 1e-7)
            return bez(y1, y2, s);
        const double d = bezDeriv(cx1, cx2, s);
        if (std::abs(d) < 1e-6)
            break;
        s = std::clamp(s - err / d, 0.0, 1.0);
    }
    double lo = 0.0, hi = 1.0;
    s = u;
    for (int i = 0; i < 40; ++i) {
        const double x = bez(cx1, cx2, s);
        if (std::abs(x - u) < 1e-7)
            break;
        (x < u ? lo : hi) = s;
        s = 0.5 * (lo + hi);
    }
    return bez(y1, y2, s);
}

QString Easing::name() const
{
    if (type == Type::Linear) return QStringLiteral("Linear");
    if (type == Type::Hold) return QStringLiteral("Hold");
    if (*this == easeIn()) return QStringLiteral("Ease In");
    if (*this == easeOut()) return QStringLiteral("Ease Out");
    if (*this == easeInOut()) return QStringLiteral("Ease In-Out");
    if (*this == backOut()) return QStringLiteral("Back Out");
    if (*this == expoOut()) return QStringLiteral("Expo Out");
    return QStringLiteral("Custom Bezier");
}

double Property::valueAt(Flicks t) const
{
    if (keys.isEmpty())
        return value;
    if (t <= keys.first().time)
        return keys.first().value;
    if (t >= keys.last().time)
        return keys.last().value;
    // Binary search for the segment [k0, k1) containing t.
    auto it = std::upper_bound(keys.begin(), keys.end(), t, [](Flicks v, const Keyframe& k) { return v < k.time; });
    const Keyframe& k1 = *it;
    const Keyframe& k0 = *(it - 1);
    const double u = double(t - k0.time) / double(k1.time - k0.time);
    return k0.value + (k1.value - k0.value) * k0.out.apply(u);
}

int Property::keyIndexAt(Flicks t, Flicks tolerance) const
{
    for (int i = 0; i < keys.size(); ++i)
        if (std::abs(keys[i].time - t) <= tolerance)
            return i;
    return -1;
}

void Property::setKey(Flicks t, double v)
{
    const int i = keyIndexAt(t);
    if (i >= 0) {
        keys[i].value = v;
        return;
    }
    Keyframe k;
    k.time = t;
    k.value = v;
    // New keys inherit the easing of the segment they split.
    auto it = std::upper_bound(keys.begin(), keys.end(), t, [](Flicks a, const Keyframe& b) { return a < b.time; });
    if (it != keys.begin())
        k.out = (it - 1)->out;
    keys.insert(it, k);
}

bool Property::removeKeyAt(Flicks t)
{
    const int i = keyIndexAt(t);
    if (i < 0)
        return false;
    if (keys.size() == 1)
        value = keys.first().value; // keep the last value as the static value
    keys.removeAt(i);
    return true;
}

namespace prop {
double defaultValue(const QString& name)
{
    if (name == ScaleX || name == ScaleY || name == Opacity || name == TrimEnd)
        return 100.0;
    if (name == KeepPitch)
        return 1.0;
    if (name == CamZoom || name == CamFocus)
        return 1800.0; // ~56 degree view on a 1920 px canvas; z = 0 is in focus
    if (name.startsWith(QLatin1String("mask.")) && name.endsWith(QLatin1String(".opacity")))
        return 100.0;
    return 0.0;
}

QString displayName(const QString& name)
{
    static const QMap<QString, QString> names = {
        {AnchorX, QStringLiteral("Anchor X")},     {AnchorY, QStringLiteral("Anchor Y")},
        {PosX, QStringLiteral("Position X")},      {PosY, QStringLiteral("Position Y")},
        {ScaleX, QStringLiteral("Scale X")},       {ScaleY, QStringLiteral("Scale Y")},
        {Rotation, QStringLiteral("Rotation")},    {Opacity, QStringLiteral("Opacity")},
        {CropL, QStringLiteral("Crop Left")},      {CropR, QStringLiteral("Crop Right")},
        {CropT, QStringLiteral("Crop Top")},       {CropB, QStringLiteral("Crop Bottom")},
        {Tracking, QStringLiteral("Tracking")},    {TrimStart, QStringLiteral("Trim Start")},
        {TrimEnd, QStringLiteral("Trim End")},     {PosZ, QStringLiteral("Depth (Z)")},
        {CamX, QStringLiteral("Camera X")},        {CamY, QStringLiteral("Camera Y")},
        {CamZ, QStringLiteral("Camera Dolly")},    {CamZoom, QStringLiteral("Camera Zoom")},
        {CamFocus, QStringLiteral("Focus Distance")}, {CamAperture, QStringLiteral("Aperture (blur)")},
        {PathOffset, QStringLiteral("Path Offset")}, {Volume, QStringLiteral("Volume")},
        {TimeRemap, QStringLiteral("Speed Ramp (source s)")}, {AutoOrient, QStringLiteral("Orient Along Path")}, {LowCut, QStringLiteral("Low Cut")},
        {EqLow, QStringLiteral("Bass")}, {EqMid, QStringLiteral("Mids")}, {EqHigh, QStringLiteral("Treble")},
        {Compressor, QStringLiteral("Compressor")}, {KeepPitch, QStringLiteral("Keep Pitch")},        {Pan, QStringLiteral("Pan")},
        {FadeIn, QStringLiteral("Fade In")},       {FadeOut, QStringLiteral("Fade Out")},
    };
    if (auto it = names.constFind(name); it != names.constEnd())
        return it.value();
    // Effect / mask parameters ("fx.<uid>.<key>", "mask.<uid>.<key>") show their key.
    if (name.startsWith(QLatin1String("fx.")) || name.startsWith(QLatin1String("mask.")))
        return name.section(QLatin1Char('.'), -1);
    return name;
}
} // namespace prop

double propertyValue(const PropertyMap& props, const QString& name, Flicks sourceTime)
{
    const auto it = props.constFind(name);
    return it == props.constEnd() ? prop::defaultValue(name) : it->valueAt(sourceTime);
}

// ------------------------------------------------------------- JSON
namespace {
QJsonObject easingToJson(const Easing& e)
{
    QJsonObject o;
    o[QStringLiteral("type")] = int(e.type);
    if (e.type == Easing::Type::Bezier) {
        o[QStringLiteral("x1")] = e.x1;
        o[QStringLiteral("y1")] = e.y1;
        o[QStringLiteral("x2")] = e.x2;
        o[QStringLiteral("y2")] = e.y2;
    }
    return o;
}

Easing easingFromJson(const QJsonObject& o)
{
    Easing e;
    const int type = o.value(QStringLiteral("type")).toInt();
    e.type = type == 1 ? Easing::Type::Hold : type == 2 ? Easing::Type::Bezier : Easing::Type::Linear;
    if (e.type == Easing::Type::Bezier) {
        e.x1 = o.value(QStringLiteral("x1")).toDouble();
        e.y1 = o.value(QStringLiteral("y1")).toDouble();
        e.x2 = o.value(QStringLiteral("x2")).toDouble(1.0);
        e.y2 = o.value(QStringLiteral("y2")).toDouble(1.0);
    }
    return e;
}
} // namespace

QJsonObject propertiesToJson(const PropertyMap& props)
{
    QJsonObject out;
    for (auto it = props.cbegin(); it != props.cend(); ++it) {
        QJsonObject p;
        p[QStringLiteral("v")] = it->value;
        if (it->animated()) {
            QJsonArray keys;
            for (const Keyframe& k : it->keys) {
                QJsonObject jk;
                jk[QStringLiteral("t")] = QString::number(k.time); // 64-bit safe
                jk[QStringLiteral("v")] = k.value;
                jk[QStringLiteral("e")] = easingToJson(k.out);
                if (!k.spatialIn.isNull())
                    jk[QStringLiteral("si")] = QJsonArray{k.spatialIn.x(), k.spatialIn.y()};
                if (!k.spatialOut.isNull())
                    jk[QStringLiteral("so")] = QJsonArray{k.spatialOut.x(), k.spatialOut.y()};
                keys.append(jk);
            }
            p[QStringLiteral("k")] = keys;
        }
        out[it.key()] = p;
    }
    return out;
}

PropertyMap propertiesFromJson(const QJsonObject& obj)
{
    PropertyMap props;
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        const QJsonObject p = it.value().toObject();
        Property prop;
        prop.value = p.value(QStringLiteral("v")).toDouble(prop::defaultValue(it.key()));
        for (const QJsonValue& v : p.value(QStringLiteral("k")).toArray()) {
            const QJsonObject jk = v.toObject();
            Keyframe k;
            k.time = jk.value(QStringLiteral("t")).toString().toLongLong();
            k.value = jk.value(QStringLiteral("v")).toDouble();
            k.out = easingFromJson(jk.value(QStringLiteral("e")).toObject());
            const QJsonArray si = jk.value(QStringLiteral("si")).toArray(), so = jk.value(QStringLiteral("so")).toArray();
            if (si.size() == 2)
                k.spatialIn = QPointF(si[0].toDouble(), si[1].toDouble());
            if (so.size() == 2)
                k.spatialOut = QPointF(so[0].toDouble(), so[1].toDouble());
            prop.keys.push_back(k);
        }
        std::sort(prop.keys.begin(), prop.keys.end(), [](const Keyframe& a, const Keyframe& b) { return a.time < b.time; });
        props.insert(it.key(), prop);
    }
    return props;
}

} // namespace mf
