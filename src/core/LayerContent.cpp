#include "LayerContent.h"

namespace mf {

QString clipKindName(ClipKind k)
{
    switch (k) {
    case ClipKind::Media: return QStringLiteral("Media");
    case ClipKind::Text: return QStringLiteral("Text");
    case ClipKind::Shape: return QStringLiteral("Shape");
    case ClipKind::Solid: return QStringLiteral("Solid Colour");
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
    a.type = Type(std::clamp(o.value("type").toInt(), 0, int(Type::Tracking)));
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
    }
    return {};
}

// ------------------------------------------------------------------ text
QJsonObject TextStyle::toJson() const
{
    return {{"text", text},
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

} // namespace mf
