#include "TemplateEngine.h"

#include "Effects.h"
#include "Layers.h"
#include "Compositor.h"
#include "MotionPresets.h"
#include "Particles.h"
#include "Project.h"
#include "TimelineCommands.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <cmath>

// Q_INIT_RESOURCE must be used outside any namespace.
static void initTemplateResources()
{
    Q_INIT_RESOURCE(templates);
}

namespace mf {

// =============================================================== parsing
const TemplateSlot* TemplateDef::slot(const QString& slotId) const
{
    for (const TemplateSlot& s : inputs)
        if (s.id == slotId)
            return &s;
    return nullptr;
}

TemplateDef TemplateDef::fromJson(const QJsonObject& o, QString* error)
{
    TemplateDef t;
    if (o.value("format").toString() != QLatin1String("MotionForgeTemplate")) {
        if (error) *error = QStringLiteral("Not a MotionForge template.");
        return t;
    }
    if (o.value("version").toInt() > 1) {
        if (error) *error = QStringLiteral("Template needs a newer version of MotionForge.");
        return t;
    }
    t.id = o.value("id").toString();
    t.name = o.value("name").toString(t.id);
    t.category = o.value("category").toString(QStringLiteral("General"));
    t.description = o.value("description").toString();
    const QJsonObject canvas = o.value("canvas").toObject();
    t.canvas = QSize(canvas.value("width").toInt(1920), canvas.value("height").toInt(1080));
    t.fps = {o.value("fps").toInt(30), 1};
    t.grade = o.value("grade").toString(QStringLiteral("none"));
    static const QHash<QString, TemplateSlot::Type> types = {
        {"text", TemplateSlot::Type::Text},     {"text-list", TemplateSlot::Type::TextList},
        {"color", TemplateSlot::Type::Colour},  {"image", TemplateSlot::Type::Image},
        {"media", TemplateSlot::Type::Media},   {"media-list", TemplateSlot::Type::MediaList},
        {"audio", TemplateSlot::Type::Audio}};
    for (const QJsonValue& v : o.value("slots").toArray()) {
        const QJsonObject so = v.toObject();
        TemplateSlot s;
        s.id = so.value("id").toString();
        const QString type = so.value("type").toString();
        if (s.id.isEmpty() || !types.contains(type)) {
            if (error) *error = QStringLiteral("Bad slot \"%1\" (type \"%2\").").arg(s.id, type);
            return {};
        }
        s.type = types.value(type);
        s.label = so.value("label").toString(s.id);
        s.hint = so.value("hint").toString();
        s.defaultValue = so.value("default").toString();
        s.required = so.value("required").toBool();
        s.minItems = so.value("min").toInt(s.required ? 1 : 0);
        t.inputs.push_back(s);
    }
    if (t.id.isEmpty() || !o.value("sections").isArray()) {
        if (error) *error = QStringLiteral("Template has no id or sections.");
        return {};
    }
    t.json = o;
    return t;
}

QVector<TemplateDef> loadTemplates(const QString& userDir, QStringList* errors)
{
    initTemplateResources();
    QVector<TemplateDef> out;
    auto load = [&](const QString& path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            if (errors) *errors << QStringLiteral("%1: cannot open").arg(path);
            return;
        }
        QJsonParseError pe;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
        QString err;
        TemplateDef t = doc.isObject() ? TemplateDef::fromJson(doc.object(), &err) : TemplateDef();
        if (!doc.isObject())
            err = pe.errorString();
        if (t.id.isEmpty()) {
            if (errors) *errors << QStringLiteral("%1: %2").arg(QFileInfo(path).fileName(), err);
            return;
        }
        t.sourcePath = path;
        for (TemplateDef& existing : out)
            if (existing.id == t.id) {
                existing = t; // user template overrides a built-in one
                return;
            }
        out.push_back(t);
    };
    QDirIterator builtIn(QStringLiteral(":/templates"), {QStringLiteral("*.json")}, QDir::Files);
    QStringList paths;
    while (builtIn.hasNext())
        paths << builtIn.next();
    paths.sort();
    for (const QString& p : paths)
        load(p);
    if (!userDir.isEmpty()) {
        QDirIterator user(userDir, {QStringLiteral("*.mftemplate.json")}, QDir::Files);
        while (user.hasNext())
            load(user.next());
    }
    return out;
}

const QVector<ColourLook>& colourLooks()
{
    static const QVector<ColourLook> looks = {
        {"none", "None"},           {"vibrant", "Vibrant"},   {"warm", "Warm"},       {"cool", "Cool"},
        {"cinematic", "Cinematic"}, {"bw", "Black & White"},  {"vintage", "Vintage"},
    };
    return looks;
}

// ============================================================ generator
namespace {

QString shortId() { return Timeline::newId().left(8); }

Easing easingByName(const QString& n)
{
    if (n == QLatin1String("linear")) return Easing::linear();
    if (n == QLatin1String("hold")) return Easing::hold();
    if (n == QLatin1String("easeIn")) return Easing::easeIn();
    if (n == QLatin1String("easeOut")) return Easing::easeOut();
    if (n == QLatin1String("backOut")) return Easing::backOut();
    if (n == QLatin1String("expoOut")) return Easing::expoOut();
    return Easing::easeInOut();
}

bool isPixelProperty(const QString& name)
{
    static const QSet<QString> px = {prop::PosX, prop::PosY, prop::PosZ, prop::AnchorX, prop::AnchorY, prop::Tracking,
                                     prop::CamX, prop::CamY, prop::CamZ, prop::CamZoom, prop::CamFocus};
    return px.contains(name);
}

struct Scope {
    const TemplateDef* tpl = nullptr;
    const GeneratorInput* in = nullptr;
    const Project* project = nullptr;
    const BeatInfo* beats = nullptr; // null when not syncing
    double unit = 1.0;               // template units -> canvas pixels
    QSizeF canvas;
    Flicks frame = 0;
    // Per scene
    QString item;
    QString caption;
    int index = 0;
    QJsonObject section;
};

QString slotText(const Scope& sc, const QString& id)
{
    if (id == QLatin1String("item")) return sc.item;
    if (id == QLatin1String("caption")) return sc.caption;
    if (id == QLatin1String("index")) return QString::number(sc.index + 1);
    if (const TemplateSlot* s = sc.tpl->slot(id)) {
        switch (s->type) {
        case TemplateSlot::Type::Colour:
            return colorToString(sc.in->colours.value(id, colorFromString(s->defaultValue, 0xFFFFFFFF)));
        case TemplateSlot::Type::Image:
        case TemplateSlot::Type::Media:
        case TemplateSlot::Type::Audio:
            return sc.in->media.value(id);
        default:
            return sc.in->texts.contains(id) ? sc.in->texts.value(id) : s->defaultValue;
        }
    }
    return {};
}

QString substitute(const Scope& sc, const QString& s)
{
    static const QRegularExpression re(QStringLiteral(R"(\{\{\s*([A-Za-z0-9_-]+)\s*\}\})"));
    QString out = s;
    QRegularExpressionMatchIterator it = re.globalMatch(s);
    QVector<std::pair<QString, QString>> repl;
    while (it.hasNext()) {
        const auto m = it.next();
        repl.push_back({m.captured(0), slotText(sc, m.captured(1))});
    }
    for (const auto& [from, to] : repl)
        out.replace(from, to);
    return out.trimmed();
}

Flicks snapFrame(Flicks t, Flicks frame) { return Flicks(std::llround(double(t) / double(frame))) * frame; }

// "beat:N" / "downbeat:N" / seconds -> absolute time inside a section.
Flicks resolveTime(const Scope& sc, const QJsonValue& v, Flicks secStart, Flicks secEnd, bool fromEndIfNegative)
{
    if (v.isString()) {
        const QString s = v.toString();
        const bool down = s.startsWith(QLatin1String("downbeat:"));
        if (s.startsWith(QLatin1String("beat:")) || down) {
            const int n = s.section(':', 1).toInt();
            if (sc.beats) {
                const QVector<Flicks>& list = down ? sc.beats->downbeats : sc.beats->beats;
                auto it = std::lower_bound(list.begin(), list.end(), secStart);
                const qsizetype idx = (it - list.begin()) + n;
                if (idx >= 0 && idx < list.size())
                    return std::min(list[idx], secEnd);
            }
            return std::min(secEnd, secStart + time::fromSeconds(n * (down ? 2.0 : 0.5))); // 120 BPM fallback
        }
        return secStart + time::fromSeconds(s.toDouble());
    }
    const double sec = v.toDouble();
    if (sec < 0 && fromEndIfNegative)
        return secEnd + time::fromSeconds(sec);
    return secStart + time::fromSeconds(sec);
}

QVector<Keyframe> parseKeys(const QJsonArray& arr, const Clip& c, double scale)
{
    QVector<Keyframe> keys;
    for (const QJsonValue& kv : arr) {
        const QJsonArray k = kv.toArray();
        if (k.size() < 2)
            continue;
        double t = k.at(0).toDouble();
        Flicks local = t < 0 ? c.duration + time::fromSeconds(t) : time::fromSeconds(t);
        local = std::clamp<Flicks>(local, 0, c.duration);
        Keyframe key;
        key.time = c.sourceTime(c.start + local);
        key.value = k.at(1).toDouble() * scale;
        key.out = easingByName(k.size() > 2 ? k.at(2).toString() : QString());
        keys.push_back(key);
    }
    std::sort(keys.begin(), keys.end(), [](const Keyframe& a, const Keyframe& b) { return a.time < b.time; });
    return keys;
}

void setProp(Clip& c, const QString& name, const QJsonValue& v, double scale)
{
    Property p;
    if (v.isArray()) {
        p.keys = parseKeys(v.toArray(), c, scale);
        p.value = p.keys.isEmpty() ? prop::defaultValue(name) : p.keys.first().value;
    } else {
        p.value = v.toDouble() * scale;
    }
    c.props[name] = p;
}

TextAnimation::Type animTypeByName(const QString& n)
{
    static const QHash<QString, TextAnimation::Type> m = {
        {"None", TextAnimation::Type::None},       {"Fade", TextAnimation::Type::Fade},
        {"SlideUp", TextAnimation::Type::SlideUp}, {"SlideDown", TextAnimation::Type::SlideDown},
        {"Pop", TextAnimation::Type::Pop},         {"Typewriter", TextAnimation::Type::Typewriter},
        {"Tracking", TextAnimation::Type::Tracking}, {"Scramble", TextAnimation::Type::Scramble},
        {"Glitch", TextAnimation::Type::Glitch}};
    return m.value(n, TextAnimation::Type::None);
}

QJsonObject textAnimation(const QJsonObject& a)
{
    TextAnimation t;
    t.type = animTypeByName(a.value("type").toString());
    const QString unit = a.value("unit").toString();
    t.unit = unit == QLatin1String("Word") ? TextAnimation::Unit::Word
             : unit == QLatin1String("Line") ? TextAnimation::Unit::Line : TextAnimation::Unit::Character;
    const QString order = a.value("order").toString();
    t.order = order == QLatin1String("Backward")     ? TextAnimation::Order::Backward
              : order == QLatin1String("FromCentre") ? TextAnimation::Order::FromCentre
              : order == QLatin1String("Random")     ? TextAnimation::Order::Random
                                                     : TextAnimation::Order::Forward;
    t.duration = a.value("duration").toDouble(t.duration);
    t.stagger = a.value("stagger").toDouble(t.stagger);
    if (a.contains("easing"))
        t.easing = easingByName(a.value("easing").toString());
    return t.toJson();
}

TransitionRef transitionFrom(const QJsonObject& o)
{
    TransitionRef t;
    t.type = o.value("type").toString();
    t.duration = time::fromSeconds(o.value("duration").toDouble(0.5));
    const QString d = o.value("direction").toString(QStringLiteral("right"));
    t.direction = d == QLatin1String("left") ? 0 : d == QLatin1String("up") ? 2 : d == QLatin1String("down") ? 3 : 1;
    return t;
}

BlendMode blendByName(const QString& n)
{
    for (int i = 0; i <= int(BlendMode::Exclusion); ++i)
        if (blendModeName(BlendMode(i)).remove(QLatin1Char(' ')).compare(QString(n).remove(QLatin1Char(' ')),
                                                                         Qt::CaseInsensitive) == 0)
            return BlendMode(i);
    return BlendMode::Normal;
}

void addEffect(Clip& c, LayerLook& look, const QString& type, const QJsonObject& params, const QJsonObject& settings,
               const Scope& sc)
{
    const EffectDef* def = findEffect(type);
    if (!def)
        return;
    EffectRef e;
    e.uid = shortId();
    e.type = type;
    for (const SettingDef& sd : def->settings)
        e.settings[sd.key] = settings.contains(sd.key) ? substitute(sc, settings.value(sd.key).toString()) : sd.def;
    look.effects.push_back(e);
    for (const ParamDef& pd : def->params) {
        const double scale = pd.pixels ? sc.unit : 1.0;
        if (params.contains(pd.key))
            setProp(c, effectPropertyName(e.uid, pd.key), params.value(pd.key), scale);
        else
            setProp(c, effectPropertyName(e.uid, pd.key), pd.def * (pd.pixels ? sc.unit : 1.0), 1.0);
    }
}

// Makes text fit a box: first wrap long single-line text onto 2-4 balanced
// lines, then shrink only if still needed (re-measured until it fits;
// font sizes are whole pixels so one scaling step can land slightly over).
TextStyle fitText(TextStyle ts, double maxW, double maxH)
{
    auto size = [&](const TextStyle& t) { return layoutText(t, 0)->bounds.size(); };
    if (size(ts).width() > maxW && !ts.text.contains(QLatin1Char('\n')) && ts.text.contains(QLatin1Char(' '))) {
        const QStringList words = ts.text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (int lines = 2; lines <= std::min(4, int(words.size())); ++lines) {
            // Greedy split into `lines` lines of roughly equal character count.
            const int target = int(ts.text.size()) / lines;
            QStringList out;
            QString cur;
            for (const QString& w : words) {
                if (!cur.isEmpty() && cur.size() + 1 + w.size() > target && out.size() < lines - 1) {
                    out << cur;
                    cur = w;
                } else {
                    cur = cur.isEmpty() ? w : cur + QLatin1Char(' ') + w;
                }
            }
            out << cur;
            TextStyle wrapped = ts;
            wrapped.text = out.join(QLatin1Char('\n'));
            const QSizeF sz = size(wrapped);
            if (sz.width() <= maxW && sz.height() <= maxH) {
                ts = wrapped;
                break;
            }
            if (lines == std::min(4, int(words.size())))
                ts = wrapped; // still too big: shrink below
        }
    }
    for (int i = 0; i < 6; ++i) {
        const QSizeF sz = size(ts);
        const double k = std::min(maxW / std::max(1.0, sz.width()), maxH / std::max(1.0, sz.height()));
        if (k >= 1.0)
            break;
        ts.size = std::max(8.0, std::floor(ts.size * k * 0.99));
    }
    return ts;
}

struct Placed {
    double order = 0; // track order (template "layer")
    Clip clip;
    QString ref, parentRef; // "clip" layers: original ids (parents are re-linked after placing)
    bool withAudio = false; // "clip" layers: also place the media's sound
};

// {{slot}} placeholders inside every string of a JSON value (saved timeline layers).
QJsonValue substituteAll(const Scope& sc, const QJsonValue& v)
{
    if (v.isString()) {
        const QString s = v.toString();
        return s.contains(QLatin1String("{{")) ? QJsonValue(substitute(sc, s)) : v;
    }
    if (v.isArray()) {
        QJsonArray a;
        for (const QJsonValue& x : v.toArray())
            a.append(substituteAll(sc, x));
        return a;
    }
    if (v.isObject()) {
        QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it)
            it.value() = substituteAll(sc, it.value());
        return o;
    }
    return v;
}

// Template canvas -> project canvas for a saved layer (pixel values only).
void scaleClipPixels(Clip& c, double unit)
{
    if (std::abs(unit - 1.0) < 1e-9)
        return;
    for (auto it = c.props.begin(); it != c.props.end(); ++it) {
        const QString& n = it.key();
        const bool maskPx = n.startsWith(QLatin1String("mask.")) &&
                            (n.endsWith(QLatin1String(".x")) || n.endsWith(QLatin1String(".y")) ||
                             n.endsWith(QLatin1String(".w")) || n.endsWith(QLatin1String(".h")) ||
                             n.endsWith(QLatin1String(".feather")));
        if (!isPixelProperty(n) && !maskPx)
            continue;
        it->value *= unit;
        for (Keyframe& k : it->keys) {
            k.value *= unit;
            k.spatialIn *= unit;
            k.spatialOut *= unit;
        }
    }
    for (const char* k : {"size", "strokeWidth", "width", "height", "corner"})
        if (c.content.value(k).isDouble())
            c.content[k] = c.content.value(k).toDouble() * unit;
    LayerLook look = LayerLook::fromJson(c.look);
    bool masks = false;
    for (MaskRef& m : look.masks)
        for (MaskPoint& p : m.points) {
            p.p *= unit;
            p.in *= unit;
            p.out *= unit;
            masks = true;
        }
    if (masks)
        c.look = look.toJson();
}

// A layer saved from a timeline ("Save Timeline as Template"): an exact copy
// of the clip with {{slot}} placeholders filled in.
bool instantiateClip(const QJsonObject& spec, Scope& sc, Clip c, Placed* out, QStringList* warnings)
{
    const QJsonObject j = spec.value("clip").toObject();
    c.kind = ClipKind(std::clamp(j.value("kind").toInt(), 0, int(ClipKind::Particles)));
    c.sourceIn = j.value("sourceIn").toString().toLongLong();
    c.speed = j.value("speed").toDouble(1.0);
    c.reversed = j.value("reversed").toBool();
    c.enabled = j.value("enabled").toBool(true);
    c.content = substituteAll(sc, j.value("content")).toObject();
    c.look = substituteAll(sc, j.value("look")).toObject();
    c.props = propertiesFromJson(j.value("props").toObject());
    if (c.kind == ClipKind::Text && c.content.value("text").toString().trimmed().isEmpty())
        return false; // an optional text left empty
    if (c.kind == ClipKind::Media) {
        c.mediaId = substitute(sc, spec.value("media").toString());
        const MediaItem* m = sc.project->findMedia(c.mediaId);
        if (!m)
            return false;
        if (m->type == MediaType::Audio) {
            if (warnings) *warnings << QStringLiteral("\"%1\" is audio; it can't be used as a picture.").arg(m->displayName());
            return false;
        }
        if (m->type == MediaType::Video) {
            // The replacement may be shorter than the original footage.
            const Flicks avail = m->info.duration;
            const Flicks need = c.hasSpeedRamp() ? c.sourceSpan() : Flicks(double(c.duration) * c.speed);
            if (avail > 0 && c.sourceIn + need > avail) {
                const Flicks shift = std::min(c.sourceIn, c.sourceIn + need - avail);
                c.sourceIn -= shift;
                for (auto it = c.props.begin(); it != c.props.end(); ++it)
                    for (Keyframe& k : it->keys)
                        if (it.key() == prop::TimeRemap)
                            k.value -= time::toSeconds(shift);
                        else
                            k.time -= shift;
                if (avail < need && warnings)
                    *warnings << QStringLiteral("\"%1\" is shorter than its place in the template; its last frame is held.")
                                     .arg(m->displayName());
            }
            out->withAudio = spec.value("audio").toBool() && m->info.hasAudio;
        }
    }
    scaleClipPixels(c, sc.unit);
    out->order = spec.value("layer").toDouble(0);
    out->ref = spec.value("ref").toString();
    out->parentRef = j.value("parent").toString();
    out->clip = c;
    return true;
}

// Instantiates one layer spec inside [secStart, secEnd]; returns false if skipped.
bool instantiate(const QJsonObject& spec, Scope& sc, Flicks secStart, Flicks secEnd, Placed* out, QStringList* warnings)
{
    if (spec.contains("if") && substitute(sc, QStringLiteral("{{%1}}").arg(spec.value("if").toString())).isEmpty())
        return false;
    Clip c;
    c.id = Timeline::newId();
    Flicks start = spec.contains("start") ? resolveTime(sc, spec.value("start"), secStart, secEnd, true) : secStart;
    Flicks end = secEnd;
    if (spec.contains("duration"))
        end = start + time::fromSeconds(spec.value("duration").toDouble());
    else if (spec.contains("end"))
        end = resolveTime(sc, spec.value("end"), secStart, secEnd, true);
    start = snapFrame(std::max<Flicks>(0, start), sc.frame);
    end = snapFrame(end, sc.frame);
    if (end - start < sc.frame)
        return false;
    c.start = start;
    c.duration = end - start;

    const QString kind = spec.value("kind").toString();
    if (kind == QLatin1String("clip"))
        return instantiateClip(spec, sc, c, out, warnings);
    double baseScale = 100.0; // media fitting; motion presets scale relative to it
    if (kind == QLatin1String("text")) {
        c.kind = ClipKind::Text;
        QJsonObject style = spec.value("style").toObject();
        const QString text = substitute(sc, spec.value("text").toString());
        if (text.isEmpty())
            return false;
        style["text"] = text;
        for (const char* k : {"fill", "fill2", "stroke"})
            if (style.contains(k))
                style[k] = substitute(sc, style.value(k).toString());
        style["size"] = style.value("size").toDouble(100) * sc.unit;
        style["strokeWidth"] = style.value("strokeWidth").toDouble(0) * sc.unit;
        if (style.contains("in"))
            style["in"] = textAnimation(style.value("in").toObject());
        if (style.contains("out"))
            style["out"] = textAnimation(style.value("out").toObject());
        c.content = fitText(TextStyle::fromJson(style), sc.canvas.width() * spec.value("maxWidth").toDouble(0.9),
                            sc.canvas.height() * 0.6)
                        .toJson();
    } else if (kind == QLatin1String("shape")) {
        c.kind = ClipKind::Shape;
        QJsonObject shape = spec.value("shape").toObject();
        for (const char* k : {"fill", "stroke"})
            if (shape.contains(k))
                shape[k] = substitute(sc, shape.value(k).toString());
        for (const char* k : {"width", "height", "corner", "strokeWidth"})
            if (shape.contains(k))
                shape[k] = shape.value(k).toDouble() * sc.unit;
        static const QHash<QString, int> types = {{"rectangle", 0}, {"ellipse", 1}, {"polygon", 2}, {"star", 3}};
        if (shape.value("type").isString())
            shape["type"] = types.value(shape.value("type").toString(), 0);
        c.content = ShapeStyle::fromJson(shape).toJson();
    } else if (kind == QLatin1String("solid")) {
        c.kind = ClipKind::Solid;
        SolidStyle s;
        s.color = colorFromString(substitute(sc, spec.value("color").toString()), 0xFF000000);
        c.content = s.toJson();
    } else if (kind == QLatin1String("adjustment")) {
        c.kind = ClipKind::Adjustment;
    } else if (kind == QLatin1String("particles")) {
        c.kind = ClipKind::Particles;
        bool ok = false;
        ParticleStyle ps = particlePreset(spec.value("preset").toString(QStringLiteral("confetti")), sc.canvas.width(),
                                          sc.canvas.height(), &ok);
        if (!ok && warnings)
            *warnings << QStringLiteral("Unknown particle preset \"%1\".").arg(spec.value("preset").toString());
        QJsonObject json = ps.toJson();
        static const QSet<QString> pixels = {"originX", "originY", "emitterWidth", "emitterHeight",
                                             "speed", "gravity", "size", "wobble"};
        const QJsonObject over = spec.value("particles").toObject();
        for (auto it = over.begin(); it != over.end(); ++it) {
            if (it.key() == QLatin1String("colors")) {
                QJsonArray cols;
                for (const QJsonValue& v : it.value().toArray())
                    cols.append(substitute(sc, v.toString()));
                json[it.key()] = cols;
            } else {
                json[it.key()] = pixels.contains(it.key()) ? QJsonValue(it.value().toDouble() * sc.unit) : it.value();
            }
        }
        c.content = ParticleStyle::fromJson(json).toJson();
    } else if (kind == QLatin1String("camera")) {
        c.kind = ClipKind::Camera;
    } else if (kind == QLatin1String("media")) {
        c.kind = ClipKind::Media;
        c.mediaId = substitute(sc, spec.value("media").toString());
        const MediaItem* m = sc.project->findMedia(c.mediaId);
        if (!m)
            return false;
        if (m->type == MediaType::Audio) {
            if (warnings) *warnings << QStringLiteral("\"%1\" is audio; it can't be used as a picture.").arg(m->displayName());
            return false;
        }
        // Videos: the best stretch for this scene when analysed (sharp, well
        // lit, steady, no shot change inside); otherwise skip the first 10 %
        // (often a slow start).
        if (m->type == MediaType::Video) {
            const Flicks avail = m->info.duration;
            if (avail < c.duration && warnings)
                *warnings << QStringLiteral("\"%1\" is shorter than its scene; its last frame is held.").arg(m->displayName());
            const auto best = sc.in->moments.constFind(c.mediaId);
            const bool analysed = best != sc.in->moments.constEnd() && best->valid;
            if (analysed)
                c.sourceIn = std::clamp<Flicks>(best->bestStart(c.duration), 0, std::max<Flicks>(0, avail - c.duration));
            else
                c.sourceIn = std::clamp<Flicks>(avail / 10, 0, std::max<Flicks>(0, avail - c.duration));
            // Speech: both ends in pauses, never inside a word.
            if (const auto words = sc.in->speech.constFind(c.mediaId); words != sc.in->speech.constEnd() && !words->isEmpty())
                c.sourceIn = speechAwareStart(*words, analysed ? &*best : nullptr, c.sourceIn, c.duration, avail).start;
            out->withAudio = sc.in->keepSound.contains(c.mediaId) && m->info.hasAudio;
        }
        // Fitting: media is shown "contained" in the canvas by default.
        const QSizeF native = m->info.width > 0 ? QSizeF(m->info.width, m->info.height) : sc.canvas;
        const QSizeF fit = native.scaled(sc.canvas, Qt::KeepAspectRatio);
        const QString mode = spec.value("fit").toString(QStringLiteral("contain"));
        if (mode == QLatin1String("cover")) {
            baseScale = 100.0 * std::max(sc.canvas.width() / fit.width(), sc.canvas.height() / fit.height());
        } else if (mode == QLatin1String("box")) {
            const QJsonArray box = spec.value("box").toArray();
            const double bw = box.at(0).toDouble(500) * sc.unit, bh = box.at(1).toDouble(500) * sc.unit;
            baseScale = 100.0 * std::min(bw / fit.width(), bh / fit.height());
        }
    } else {
        if (warnings) *warnings << QStringLiteral("Unknown layer kind \"%1\".").arg(kind);
        return false;
    }

    // Motion preset first, then explicit properties override.
    QString motion = spec.value("motion").toString();
    if (motion == QLatin1String("auto")) {
        const QJsonArray list = sc.section.value("motions").toArray();
        motion = list.isEmpty() ? QStringLiteral("kenburns-in") : list.at(sc.index % list.size()).toString();
    }
    if (!motion.isEmpty())
        applyMotionPreset(c, motion, sc.canvas, spec.value("motionStrength").toDouble(1.0));
    if (baseScale != 100.0) {
        for (const QString& n : {prop::ScaleX, prop::ScaleY}) {
            Property& p = c.props[n];
            if (!c.props.contains(n) || (!p.animated() && p.value == 0.0))
                p.value = 100.0;
            p.value *= baseScale / 100.0;
            for (Keyframe& k : p.keys)
                k.value *= baseScale / 100.0;
        }
    }
    // Face-centred crop: when the picture is bigger than the canvas (cover /
    // box fit, or a landscape video in a vertical canvas), move the visible
    // part towards the main face of the chosen moment, never past the edge.
    if (kind == QLatin1String("media") && baseScale > 100.0) {
        const auto an = sc.in->moments.constFind(c.mediaId);
        const MediaItem* m = sc.project->findMedia(c.mediaId);
        const FrameFaces* f = an != sc.in->moments.constEnd() ? an->facesAt(c.sourceIn + c.duration / 2) : nullptr;
        if (f && f->count > 0 && m) {
            const QSizeF native = m->info.width > 0 ? QSizeF(m->info.width, m->info.height) : sc.canvas;
            const QSizeF fit = native.scaled(sc.canvas, Qt::KeepAspectRatio); // content size at scale 100 %
            const double s = baseScale / 100.0;
            const QPointF face((f->main.center().x() - 0.5) * fit.width(), (f->main.center().y() - 0.5) * fit.height());
            const double roomX = std::max(0.0, (fit.width() * s - sc.canvas.width()) / (2 * s));
            const double roomY = std::max(0.0, (fit.height() * s - sc.canvas.height()) / (2 * s));
            Property ax, ay;
            ax.value = std::clamp(face.x(), -roomX, roomX);
            ay.value = std::clamp(face.y(), -roomY, roomY);
            c.props[prop::AnchorX] = ax;
            c.props[prop::AnchorY] = ay;
        }
    }
    if (!motion.isEmpty() && motion != QLatin1String("none")) // lets the Inspector re-apply presets in place
        c.content[kMotionBaseKey] = QJsonObject{{prop::ScaleX, baseScale}, {prop::ScaleY, baseScale}};
    const QJsonObject props = spec.value("props").toObject();
    for (auto it = props.begin(); it != props.end(); ++it) {
        double scale = isPixelProperty(it.key()) ? sc.unit : 1.0;
        if ((it.key() == prop::ScaleX || it.key() == prop::ScaleY))
            scale = baseScale / 100.0; // template scales are relative to the fitted size
        setProp(c, it.key(), it.value(), scale);
    }

    // Look: effects, transitions, blend, 3D...
    LayerLook look;
    const QJsonObject lk = spec.value("look").toObject();
    if (lk.contains("blend"))
        look.blend = blendByName(lk.value("blend").toString());
    look.is3D = lk.value("is3D").toBool();
    look.motionBlur = lk.value("motionBlur").toBool();
    if (lk.contains("in")) {
        if (lk.value("in").toString() == QLatin1String("auto")) {
            const QJsonArray list = sc.section.value("transitions").toArray();
            if (!list.isEmpty()) {
                look.in.type = list.at(sc.index % list.size()).toString();
                Flicks d = time::fromSeconds(sc.section.value("transitionDuration").toDouble(0.5));
                if (sc.beats)
                    d = std::min(d, sc.beats->beatIntervalAt(c.start));
                look.in.duration = std::min(d, c.duration / 2);
            }
        } else {
            look.in = transitionFrom(lk.value("in").toObject());
        }
    }
    if (lk.contains("out"))
        look.out = transitionFrom(lk.value("out").toObject());
    for (const QJsonValue& ev : spec.value("effects").toArray()) {
        const QJsonObject eo = ev.toObject();
        addEffect(c, look, eo.value("type").toString(), eo.value("params").toObject(), eo.value("settings").toObject(), sc);
    }
    c.look = look.toJson();

    out->order = spec.value("layer").toDouble(0);
    out->clip = c;
    return true;
}

void addLookLayer(const QString& id, Flicks total, double order, const Scope& sc, QVector<Placed>& placed)
{
    if (id.isEmpty() || id == QLatin1String("none") || total <= 0)
        return;
    struct Fx {
        const char* type;
        QJsonObject params;
        QJsonObject settings;
    };
    QVector<Fx> fx;
    if (id == QLatin1String("vibrant"))
        fx = {{"colour", {{"saturation", 128}, {"contrast", 12}}, {}}};
    else if (id == QLatin1String("warm"))
        fx = {{"colour", {{"temperature", 28}, {"saturation", 110}}, {}}, {"vignette", {{"amount", 30}}, {}}};
    else if (id == QLatin1String("cool"))
        fx = {{"colour", {{"temperature", -28}, {"tint", 6}, {"contrast", 6}}, {}}};
    else if (id == QLatin1String("cinematic"))
        fx = {{"colour", {{"contrast", 18}, {"saturation", 88}, {"temperature", -8}}, {}},
              {"gradient", {{"angle", 90}, {"opacity", 22}}, {{"color1", "#ff0b6e7a"}, {"color2", "#ffff8a3d"}, {"mode", "1"}}},
              {"vignette", {{"amount", 40}}, {}}};
    else if (id == QLatin1String("bw"))
        fx = {{"colour", {{"saturation", 0}, {"contrast", 22}}, {}}};
    else if (id == QLatin1String("vintage"))
        fx = {{"colour", {{"saturation", 78}, {"temperature", 22}, {"contrast", -8}, {"brightness", 4}}, {}},
              {"grain", {{"amount", 9}}, {}}, {"vignette", {{"amount", 45}}, {}}};
    else
        return;
    Placed p;
    p.order = order;
    p.clip.id = Timeline::newId();
    p.clip.kind = ClipKind::Adjustment;
    p.clip.start = 0;
    p.clip.duration = total;
    LayerLook look;
    for (const Fx& f : fx)
        addEffect(p.clip, look, QString::fromLatin1(f.type), f.params, f.settings, sc);
    p.clip.look = look.toJson();
    placed.push_back(p);
}
} // namespace

GeneratorResult generateVideo(const TemplateDef& tpl, const GeneratorInput& in, const Project& project,
                              const BeatInfo* beats)
{
    GeneratorResult r;
    // ---- validate inputs
    QStringList missing;
    for (const TemplateSlot& s : tpl.inputs) {
        bool have = true;
        switch (s.type) {
        case TemplateSlot::Type::MediaList:
            have = in.lists.value(s.id).size() >= std::max(1, s.minItems) || (!s.required && s.minItems == 0);
            break;
        case TemplateSlot::Type::Image:
        case TemplateSlot::Type::Media:
        case TemplateSlot::Type::Audio:
            have = !s.required || project.findMedia(in.media.value(s.id));
            break;
        default:
            have = !s.required || !in.texts.value(s.id, s.defaultValue).trimmed().isEmpty();
        }
        if (!have)
            missing << s.label;
    }
    if (!missing.isEmpty()) {
        r.error = QStringLiteral("Please provide: %1").arg(missing.join(QStringLiteral(", ")));
        return r;
    }

    Scope sc;
    sc.tpl = &tpl;
    sc.in = &in;
    sc.project = &project;
    sc.canvas = QSizeF(project.settings().width, project.settings().height);
    sc.unit = std::min(sc.canvas.width() / tpl.canvas.width(), sc.canvas.height() / tpl.canvas.height());
    sc.frame = time::frameDuration(project.settings().frameRate);
    sc.beats = in.beatSync && beats && beats->valid() ? beats : nullptr;
    if (sc.beats)
        r.bpm = sc.beats->bpm;

    auto snapToBeat = [&](Flicks t) {
        if (!sc.beats)
            return t;
        // Nearest beat that isn't more than half a beat earlier than t.
        return sc.beats->nextBeat(t - sc.beats->beatIntervalAt(t) / 2);
    };

    QVector<Placed> placed;
    Flicks t = 0;
    const QJsonArray sections = tpl.json.value("sections").toArray();
    for (const QJsonValue& sv : sections) {
        const QJsonObject sec = sv.toObject();
        sc.section = sec;
        const QJsonArray layers = sec.value("layers").toArray();
        const QString repeat = sec.value("repeat").toString();
        if (!repeat.isEmpty()) {
            const QStringList items = in.lists.value(repeat);
            const QStringList captions = in.texts.value(sec.value("captions").toString()).split(QLatin1Char('\n'));
            const double sceneSec = in.sceneSeconds > 0 ? in.sceneSeconds : sec.value("sceneDuration").toDouble(2.5);
            int beatsPerScene = 0;
            qsizetype beatIdx = -1;
            if (sc.beats) {
                const double beatSec = 60.0 / sc.beats->bpm;
                beatsPerScene = std::max(1, int(std::lround(sceneSec / beatSec)));
                // Scenes follow the bars (4/4: even counts, 3/4: multiples of 3).
                const int bar = std::max(1, sc.beats->beatsPerBar);
                if (beatsPerScene > bar)
                    beatsPerScene = std::max(bar, int(std::lround(double(beatsPerScene) / bar)) * bar);
                else if (bar % 2 == 0 && beatsPerScene > 2 && beatsPerScene % 2)
                    ++beatsPerScene;
                t = snapToBeat(t);
                beatIdx = std::lower_bound(sc.beats->beats.begin(), sc.beats->beats.end(), t) - sc.beats->beats.begin();
            }
            qsizetype beatPos = beatIdx;
            for (int i = 0; i < items.size(); ++i) {
                sc.item = items[i];
                sc.caption = i < captions.size() ? captions[i].trimmed() : QString();
                sc.index = i;
                const double weight = std::clamp(in.sceneWeights.value(items[i], 1.0), 0.25, 4.0);
                Flicks end = t + time::fromSeconds(sceneSec * weight);
                if (beatPos >= 0) {
                    // Whole bars (or beats for short scenes), scaled by the weight.
                    int beats = std::max(1, int(std::lround(beatsPerScene * weight)));
                    const int bar = std::max(1, sc.beats->beatsPerBar);
                    if (beatsPerScene >= bar && beats > bar)
                        beats = std::max(bar, int(std::lround(double(beats) / bar)) * bar);
                    beatPos += beats;
                    if (beatPos < sc.beats->beats.size())
                        end = sc.beats->beats[beatPos];
                }
                end = snapFrame(end, sc.frame);
                // Speech: if every part of this length would cut a word, try
                // a slightly longer scene (the next beats, or up to +3 s).
                if (const auto words = in.speech.constFind(items[i]); words != in.speech.constEnd() && !words->isEmpty()) {
                    const MediaItem* m = project.findMedia(items[i]);
                    const auto an = in.moments.constFind(items[i]);
                    const ClipAnalysis* a = an != in.moments.constEnd() && an->valid ? &*an : nullptr;
                    if (m && m->type == MediaType::Video) {
                        const Flicks avail = m->info.duration;
                        auto costOf = [&](Flicks e) {
                            const Flicks len = e - t;
                            const Flicks pref = a ? a->bestStart(len) : avail / 10;
                            return speechAwareStart(*words, a, pref, len, avail).penalty +
                                   0.12 * time::toSeconds(e - end);
                        };
                        double bestCost = costOf(end);
                        Flicks bestEnd = end;
                        int extraBeats = 0;
                        for (int k = 1; k <= 12 && bestCost > 0.05; ++k) {
                            Flicks e = end + k * kFlicksPerSecond / 4;
                            if (beatPos >= 0) {
                                if (k > 3 || beatPos + k >= sc.beats->beats.size())
                                    break;
                                e = sc.beats->beats[beatPos + k];
                            }
                            e = snapFrame(e, sc.frame);
                            if (e - t > avail || e - end > 3 * kFlicksPerSecond)
                                break;
                            const double c = costOf(e);
                            if (c < bestCost - 0.05) {
                                bestCost = c;
                                bestEnd = e;
                                extraBeats = beatPos >= 0 ? k : 0;
                            }
                        }
                        end = bestEnd;
                        beatPos += extraBeats;
                    }
                }
                for (const QJsonValue& lv : layers) {
                    Placed p;
                    if (instantiate(lv.toObject(), sc, t, end, &p, &r.warnings))
                        placed.push_back(p);
                }
                t = end;
                ++r.scenes;
            }
            sc.item.clear();
            sc.caption.clear();
            sc.index = 0;
        } else {
            const Flicks start = t;
            Flicks end = snapFrame(snapToBeat(start + time::fromSeconds(sec.value("duration").toDouble(3.0))), sc.frame);
            if (end <= start)
                end = start + time::fromSeconds(sec.value("duration").toDouble(3.0));
            const qsizetype before = placed.size();
            int contentLayers = 0, contentPlaced = 0;
            for (const QJsonValue& lv : layers) {
                const QString kind = lv.toObject().value("kind").toString();
                const bool content = kind == QLatin1String("text") || kind == QLatin1String("media");
                contentLayers += content;
                Placed p;
                if (instantiate(lv.toObject(), sc, start, end, &p, &r.warnings)) {
                    placed.push_back(p);
                    contentPlaced += content;
                }
            }
            // A card whose texts / pictures were all left empty would only be a
            // blank background: leave the whole section out.
            if (contentLayers > 0 && contentPlaced == 0) {
                placed.resize(before);
                continue;
            }
            t = end;
        }
    }
    r.duration = t;
    if (r.duration <= 0) {
        r.error = QStringLiteral("The template produced an empty video.");
        return r;
    }

    // Whole-video overlays (relative to the full duration).
    sc.section = QJsonObject();
    for (const QJsonValue& lv : tpl.json.value("overlays").toArray()) {
        Placed p;
        if (instantiate(lv.toObject(), sc, 0, r.duration, &p, &r.warnings))
            placed.push_back(p);
    }
    // Colour look on its own adjustment layer (between pictures and text).
    addLookLayer(in.look.isEmpty() ? tpl.grade : in.look, r.duration, tpl.json.value("gradeLayer").toDouble(0.5), sc,
                 placed);

    // Saved timeline layers: re-link parents to the new clip ids.
    {
        QHash<QString, QString> ids;
        for (const Placed& p : placed)
            if (!p.ref.isEmpty())
                ids.insert(p.ref, p.clip.id);
        for (Placed& p : placed)
            if (!p.parentRef.isEmpty())
                p.clip.parentId = ids.value(p.parentRef);
    }
    // ---- build tracks: one video track per distinct layer order
    QVector<double> orders;
    for (const Placed& p : placed)
        if (!orders.contains(p.order))
            orders.push_back(p.order);
    std::sort(orders.begin(), orders.end());
    QVector<Track> tracks;
    for (int i = 0; i < orders.size(); ++i) {
        Track tr;
        tr.id = Timeline::newId();
        tr.type = TrackType::Video;
        tr.name = QStringLiteral("V%1").arg(i + 1);
        for (const Placed& p : placed)
            if (p.order == orders[i])
                edit::overwrite(tr.clips, p.clip);
        tracks.push_back(tr);
    }
    if (tracks.isEmpty()) {
        Track tr;
        tr.id = Timeline::newId();
        tr.name = QStringLiteral("V1");
        tracks.push_back(tr);
    }
    // ---- music
    Track a1, a2;
    a1.id = Timeline::newId();
    a1.type = TrackType::Audio;
    a1.name = QStringLiteral("A1");
    a2 = a1;
    a2.id = Timeline::newId();
    a2.name = QStringLiteral("A2");
    for (const TemplateSlot& s : tpl.inputs) {
        if (s.type != TemplateSlot::Type::Audio)
            continue;
        const MediaItem* m = project.findMedia(in.media.value(s.id));
        if (!m || !m->info.hasAudio)
            continue;
        Clip music;
        music.id = Timeline::newId();
        music.mediaId = m->id;
        music.start = 0;
        music.duration = m->info.duration > 0 ? std::min(r.duration, m->info.duration) : r.duration;
        if (m->info.duration > 0 && m->info.duration < r.duration)
            r.warnings << QStringLiteral("The music is shorter than the video (%1 s vs %2 s).")
                              .arg(time::toSeconds(m->info.duration), 0, 'f', 1)
                              .arg(time::toSeconds(r.duration), 0, 'f', 1);
        // Gentle fade-out so the music never stops abruptly at the end.
        Property fade;
        fade.value = std::min(2.0, time::toSeconds(music.duration) / 4.0);
        music.props[prop::FadeOut] = fade;
        a1.clips = {music};
        break;
    }
    // Sound of saved video layers ("audio": true), linked to the picture.
    for (Placed& p : placed) {
        if (!p.withAudio)
            continue;
        Clip a = p.clip;
        a.id = Timeline::newId();
        a.linkId = Timeline::newId();
        a.content = {};
        a.look = {};
        a.parentId.clear();
        // Short fades: no click where the sound starts or stops.
        for (const QString& f : {prop::FadeIn, prop::FadeOut})
            if (!a.props.contains(f))
                a.props[f].value = std::min(0.12, time::toSeconds(a.duration) / 4);
        for (Track& tr : tracks)
            for (Clip& v : tr.clips)
                if (v.id == p.clip.id)
                    v.linkId = a.linkId;
        edit::overwrite(a2.clips, a);
    }
    tracks << a1 << a2;
    r.tracks = tracks;
    r.ok = true;
    return r;
}

bool applyGenerated(Project& project, const TemplateDef& tpl, const GeneratorResult& result)
{
    if (!result.ok)
        return false;
    project.undoStack()->push(std::make_unique<ReplaceTracksCommand>(
        project.timeline(), QStringLiteral("Generate \"%1\"").arg(tpl.name), result.tracks));
    return true;
}

QVector<QImage> renderTemplatePreview(const TemplateDef& tpl, const GeneratorInput& input, const Project& project,
                                      QSize size, int frames, const std::atomic<bool>* cancel)
{
    QVector<QImage> out;
    const GeneratorResult r = generateVideo(tpl, input, project, nullptr);
    if (!r.ok || frames <= 0)
        return out;
    RenderContext ctx;
    ctx.timeline.tracks = r.tracks;
    ctx.timeline.duration = r.duration;
    ctx.canvas = QSize(project.settings().width, project.settings().height);
    ctx.fps = project.settings().frameRate;
    ctx.useProxies = false;
    ctx.motionBlurSamples = 1;
    for (const MediaItem& m : project.media()) {
        MediaRef ref;
        ref.id = m.id;
        ref.path = m.path;
        ref.type = m.type;
        ref.missing = m.missing;
        ref.width = m.info.width;
        ref.height = m.info.height;
        ctx.media.insert(m.id, ref);
    }
    Compositor comp(1, 4);
    for (int i = 0; i < frames; ++i) {
        if (cancel && cancel->load())
            return {};
        // Skip the very first and last moments (usually empty / fading).
        const double f = 0.06 + 0.9 * (frames == 1 ? 0.5 : double(i) / (frames - 1));
        out.push_back(comp.render(ctx, Flicks(double(r.duration) * f), size));
    }
    return out;
}

} // namespace mf
