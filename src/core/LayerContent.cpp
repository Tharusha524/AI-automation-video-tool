#include "LayerContent.h"

#include <QJsonArray>

#include <iterator>

namespace mf {

QString clipKindName(ClipKind k)
{
    switch (k) {
    case ClipKind::Media: return QStringLiteral("Media");
    case ClipKind::Text: return QStringLiteral("Text");
    case ClipKind::Shape: return QStringLiteral("Shape");
    case ClipKind::Solid: return QStringLiteral("Solid Colour");
    case ClipKind::Adjustment: return QStringLiteral("Adjustment Layer");
    case ClipKind::Camera: return QStringLiteral("Camera");
    case ClipKind::Particles: return QStringLiteral("Particles");
    }
    return {};
}

QString colorToString(quint32 argb)
{
    return QStringLiteral("#%1").arg(argb, 8, 16, QLatin1Char('0'));
}

quint32 colorFromString(const QString& s, quint32 fallback)
{
    if (!s.startsWith(QLatin1Char('#')))
        return fallback;
    bool ok = false;
    const quint32 v = s.mid(1).toUInt(&ok, 16);
    if (!ok)
        return fallback;
    return s.size() == 7 ? (0xFF000000u | v) : v; // #RRGGBB or #AARRGGBB
}

namespace {
QJsonObject easingJson(const Easing& e)
{
    return {{"type", int(e.type)}, {"x1", e.x1}, {"y1", e.y1}, {"x2", e.x2}, {"y2", e.y2}};
}
Easing easingFrom(const QJsonObject& o, const Easing& fallback)
{
    if (o.isEmpty())
        return fallback;
    Easing e;
    const int t = o.value("type").toInt();
    e.type = t == 1 ? Easing::Type::Hold : t == 2 ? Easing::Type::Bezier : Easing::Type::Linear;
    e.x1 = o.value("x1").toDouble();
    e.y1 = o.value("y1").toDouble();
    e.x2 = o.value("x2").toDouble(1.0);
    e.y2 = o.value("y2").toDouble(1.0);
    return e;
}
} // namespace

// ------------------------------------------------------------ animation
QJsonObject TextAnimation::toJson() const
{
    return {{"type", int(type)}, {"unit", int(unit)}, {"order", int(order)}, {"duration", duration},
            {"stagger", stagger}, {"easing", easingJson(easing)}};
}

TextAnimation TextAnimation::fromJson(const QJsonObject& o)
{
    TextAnimation a;
    a.type = Type(std::clamp(o.value("type").toInt(), 0, int(Type::Glitch)));
    a.unit = Unit(std::clamp(o.value("unit").toInt(), 0, int(Unit::Line)));
    a.order = Order(std::clamp(o.value("order").toInt(), 0, int(Order::Random)));
    a.duration = std::max(0.01, o.value("duration").toDouble(a.duration));
    a.stagger = std::max(0.0, o.value("stagger").toDouble(a.stagger));
    a.easing = easingFrom(o.value("easing").toObject(), a.easing);
    return a;
}

QString TextAnimation::typeName(Type t)
{
    switch (t) {
    case Type::None: return QStringLiteral("None");
    case Type::Fade: return QStringLiteral("Fade");
    case Type::SlideUp: return QStringLiteral("Slide Up");
    case Type::SlideDown: return QStringLiteral("Slide Down");
    case Type::Pop: return QStringLiteral("Pop");
    case Type::Typewriter: return QStringLiteral("Typewriter");
    case Type::Tracking: return QStringLiteral("Tracking");
    case Type::Scramble: return QStringLiteral("Scramble (decode)");
    case Type::Glitch: return QStringLiteral("Glitch");
    }
    return {};
}

// ------------------------------------------------------------------ text
QJsonObject TextStyle::toJson() const
{
    QJsonObject o{{"text", text},
            {"family", family},
            {"size", size},
            {"weight", weight},
            {"italic", italic},
            {"fill", colorToString(fill)},
            {"stroke", colorToString(stroke)},
            {"strokeWidth", strokeWidth},
            {"lineSpacing", lineSpacing},
            {"align", align},
            {"in", in.toJson()},
            {"out", out.toJson()}};
    // Optional features are only written when used (older layouts unchanged).
    if (fill2 >> 24) {
        o["fill2"] = colorToString(fill2);
        o["gradientAngle"] = gradientAngle;
    }
    if (pathType != 0) {
        o["pathType"] = pathType;
        o["pathRadius"] = pathRadius;
        o["waveAmplitude"] = waveAmplitude;
        o["waveLength"] = waveLength;
    }
    return o;
}

TextStyle TextStyle::fromJson(const QJsonObject& o)
{
    TextStyle s;
    s.text = o.value("text").toString(s.text);
    s.family = o.value("family").toString(s.family);
    s.size = std::clamp(o.value("size").toDouble(s.size), 1.0, 2000.0);
    s.weight = std::clamp(o.value("weight").toInt(s.weight), 100, 900);
    s.italic = o.value("italic").toBool();
    s.fill = colorFromString(o.value("fill").toString(), s.fill);
    s.stroke = colorFromString(o.value("stroke").toString(), s.stroke);
    s.strokeWidth = std::max(0.0, o.value("strokeWidth").toDouble());
    s.lineSpacing = std::clamp(o.value("lineSpacing").toDouble(s.lineSpacing), 0.3, 5.0);
    s.align = std::clamp(o.value("align").toInt(s.align), 0, 2);
    s.in = TextAnimation::fromJson(o.value("in").toObject());
    s.out = TextAnimation::fromJson(o.value("out").toObject());
    s.fill2 = colorFromString(o.value("fill2").toString(), 0);
    s.gradientAngle = o.value("gradientAngle").toDouble(s.gradientAngle);
    s.pathType = std::clamp(o.value("pathType").toInt(0), 0, 2);
    s.pathRadius = o.value("pathRadius").toDouble(s.pathRadius);
    if (std::abs(s.pathRadius) < 20)
        s.pathRadius = s.pathRadius < 0 ? -20 : 20;
    s.waveAmplitude = std::clamp(o.value("waveAmplitude").toDouble(s.waveAmplitude), -2000.0, 2000.0);
    s.waveLength = std::clamp(o.value("waveLength").toDouble(s.waveLength), 20.0, 20000.0);
    return s;
}

// ----------------------------------------------------------------- shape
QJsonObject ShapeStyle::toJson() const
{
    return {{"type", int(type)},       {"width", width},           {"height", height},
            {"corner", corner},        {"points", points},         {"innerRatio", innerRatio},
            {"fill", colorToString(fill)}, {"stroke", colorToString(stroke)}, {"strokeWidth", strokeWidth}};
}

ShapeStyle ShapeStyle::fromJson(const QJsonObject& o)
{
    ShapeStyle s;
    s.type = Type(std::clamp(o.value("type").toInt(), 0, int(Type::Star)));
    s.width = std::max(1.0, o.value("width").toDouble(s.width));
    s.height = std::max(1.0, o.value("height").toDouble(s.height));
    s.corner = std::max(0.0, o.value("corner").toDouble());
    s.points = std::clamp(o.value("points").toInt(s.points), 3, 64);
    s.innerRatio = std::clamp(o.value("innerRatio").toDouble(s.innerRatio), 0.05, 1.0);
    s.fill = colorFromString(o.value("fill").toString(), s.fill);
    s.stroke = colorFromString(o.value("stroke").toString(), s.stroke);
    s.strokeWidth = std::max(0.0, o.value("strokeWidth").toDouble());
    return s;
}

QString ShapeStyle::typeName(Type t)
{
    switch (t) {
    case Type::Rectangle: return QStringLiteral("Rectangle");
    case Type::Ellipse: return QStringLiteral("Ellipse");
    case Type::Polygon: return QStringLiteral("Polygon");
    case Type::Star: return QStringLiteral("Star");
    }
    return {};
}

QJsonObject SolidStyle::toJson() const
{
    return {{"color", colorToString(color)}};
}

SolidStyle SolidStyle::fromJson(const QJsonObject& o)
{
    SolidStyle s;
    s.color = colorFromString(o.value("color").toString(), s.color);
    return s;
}

// ----------------------------------------------------------- look
QString blendModeName(BlendMode m)
{
    static const char* names[] = {"Normal", "Add", "Multiply", "Screen", "Overlay", "Darken", "Lighten",
                                  "Difference", "Soft Light", "Hard Light", "Colour Dodge", "Colour Burn", "Exclusion"};
    const int i = int(m);
    return i >= 0 && i < int(std::size(names)) ? QString::fromLatin1(names[i]) : QString();
}

QString matteModeName(MatteMode m)
{
    static const char* names[] = {"None", "Alpha matte (layer above)", "Inverted alpha matte",
                                  "Luma matte (layer above)", "Inverted luma matte"};
    const int i = int(m);
    return i >= 0 && i < int(std::size(names)) ? QString::fromLatin1(names[i]) : QString();
}

QString maskPropertyName(const QString& uid, const QString& key)
{
    return QStringLiteral("mask.%1.%2").arg(uid, key);
}

namespace {
QJsonObject transitionJson(const TransitionRef& t)
{
    if (!t.active())
        return {};
    return {{"type", t.type}, {"duration", QString::number(t.duration)}, {"direction", t.direction}};
}
TransitionRef transitionFrom(const QJsonObject& o)
{
    TransitionRef t;
    t.type = o.value("type").toString();
    t.duration = std::max<Flicks>(0, o.value("duration").toString().toLongLong());
    t.direction = std::clamp(o.value("direction").toInt(1), 0, 3);
    return t;
}
} // namespace

QJsonObject LayerLook::toJson() const
{
    QJsonObject o;
    if (blend != BlendMode::Normal) o["blend"] = int(blend);
    if (matte != MatteMode::None) o["matte"] = int(matte);
    if (motionBlur) o["motionBlur"] = true;
    if (is3D) o["is3D"] = true;
    if (in.active()) o["in"] = transitionJson(in);
    if (out.active()) o["out"] = transitionJson(out);
    if (!effects.isEmpty()) {
        QJsonArray a;
        for (const EffectRef& e : effects)
            a.append(QJsonObject{{"uid", e.uid}, {"type", e.type}, {"enabled", e.enabled}, {"settings", e.settings}});
        o["effects"] = a;
    }
    if (!masks.isEmpty()) {
        QJsonArray a;
        for (const MaskRef& m : masks) {
            QJsonObject mo{{"uid", m.uid}, {"shape", int(m.shape)}, {"mode", int(m.mode)}, {"invert", m.invert}};
            if (!m.points.isEmpty()) {
                QJsonArray pts;
                for (const MaskPoint& p : m.points)
                    pts.append(QJsonArray{p.p.x(), p.p.y(), p.in.x(), p.in.y(), p.out.x(), p.out.y()});
                mo["points"] = pts;
            }
            a.append(mo);
        }
        o["masks"] = a;
    }
    return o;
}

LayerLook LayerLook::fromJson(const QJsonObject& o)
{
    LayerLook l;
    l.blend = BlendMode(std::clamp(o.value("blend").toInt(), 0, int(BlendMode::Exclusion)));
    l.matte = MatteMode(std::clamp(o.value("matte").toInt(), 0, int(MatteMode::LumaInverted)));
    l.motionBlur = o.value("motionBlur").toBool();
    l.is3D = o.value("is3D").toBool();
    l.in = transitionFrom(o.value("in").toObject());
    l.out = transitionFrom(o.value("out").toObject());
    for (const QJsonValue& v : o.value("effects").toArray()) {
        const QJsonObject e = v.toObject();
        l.effects.push_back({e.value("uid").toString(), e.value("type").toString(), e.value("enabled").toBool(true),
                             e.value("settings").toObject()});
    }
    for (const QJsonValue& v : o.value("masks").toArray()) {
        const QJsonObject m = v.toObject();
        MaskRef r;
        r.uid = m.value("uid").toString();
        r.shape = MaskRef::Shape(std::clamp(m.value("shape").toInt(), 0, 2));
        for (const QJsonValue& pv : m.value("points").toArray()) {
            const QJsonArray a = pv.toArray();
            if (a.size() >= 6)
                r.points.push_back({QPointF(a[0].toDouble(), a[1].toDouble()), QPointF(a[2].toDouble(), a[3].toDouble()),
                                    QPointF(a[4].toDouble(), a[5].toDouble())});
        }
        r.mode = MaskRef::Mode(std::clamp(m.value("mode").toInt(), 0, 2));
        r.invert = m.value("invert").toBool();
        l.masks.push_back(r);
    }
    return l;
}

} // namespace mf
