#include "TemplateBuilder.h"

#include "Project.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>

namespace mf {

namespace {

bool visibleColour(const QString& s)
{
    const quint32 c = colorFromString(s, 0);
    return (c >> 24) != 0; // not fully transparent
}

// Colour strings of a layer's content that can become inputs.
QStringList contentColours(const Clip& c)
{
    QStringList out;
    auto take = [&](const char* key) {
        const QString v = c.content.value(key).toString();
        if (!v.isEmpty() && visibleColour(v))
            out << v.toLower();
    };
    switch (c.kind) {
    case ClipKind::Text:
        take("fill");
        take("fill2");
        if (c.content.value("strokeWidth").toDouble() > 0)
            take("stroke");
        break;
    case ClipKind::Shape:
        take("fill");
        if (c.content.value("strokeWidth").toDouble() > 0)
            take("stroke");
        break;
    case ClipKind::Solid:
        take("color");
        break;
    default:
        break;
    }
    return out;
}

// Replaces every string equal (ignoring case) to one of `colours` by its placeholder.
QJsonValue replaceColours(const QJsonValue& v, const QHash<QString, QString>& colours)
{
    if (v.isString()) {
        const auto it = colours.constFind(v.toString().toLower());
        return it != colours.constEnd() ? QJsonValue(*it) : v;
    }
    if (v.isArray()) {
        QJsonArray a;
        for (const QJsonValue& x : v.toArray())
            a.append(replaceColours(x, colours));
        return a;
    }
    if (v.isObject()) {
        QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it)
            it.value() = replaceColours(it.value(), colours);
        return o;
    }
    return v;
}

QString shortText(const QString& s, int n = 28)
{
    const QString one = s.simplified();
    return one.size() > n ? one.left(n - 1) + QChar(0x2026) : one;
}

// Placeholders the user typed themselves must not be filled in later.
QString escapeBraces(const QString& s)
{
    QString out = s;
    return out.replace(QLatin1String("{{"), QStringLiteral("{ {"));
}

} // namespace

QString templateIdFor(const QString& name)
{
    QString id = name.toLower();
    id.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    id.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    if (id.isEmpty())
        id = QStringLiteral("template");
    return QStringLiteral("user-") + id.left(48);
}

QVector<TemplateInputChoice> findTemplateInputs(const Project& project)
{
    QVector<TemplateInputChoice> out;
    QHash<QString, int> index; // key -> position in out
    auto add = [&](TemplateInputChoice::Kind kind, const QString& key, const QString& label, const QString& current,
                   bool editable) {
        const auto it = index.constFind(key);
        if (it != index.constEnd()) {
            ++out[*it].uses;
            return;
        }
        TemplateInputChoice c;
        c.kind = kind;
        c.key = key;
        c.label = label;
        c.current = current;
        c.editable = editable;
        c.uses = 1;
        index.insert(key, int(out.size()));
        out.push_back(c);
    };
    // Sorted by time so the inputs are asked in the order they appear.
    QVector<std::pair<const Track*, const Clip*>> clips;
    for (const Track& tr : project.timeline()->tracks())
        for (const Clip& c : tr.clips)
            clips.push_back({&tr, &c});
    std::stable_sort(clips.begin(), clips.end(), [](const auto& a, const auto& b) { return a.second->start < b.second->start; });
    int texts = 0, pictures = 0, videos = 0, colours = 0;
    for (const auto& [tr, c] : clips) {
        if (tr->type == TrackType::Audio) {
            const MediaItem* m = project.findMedia(c->mediaId);
            // Sound of a video layer comes with the video; other audio is music.
            const bool linkedToVideo = !c->linkId.isEmpty() && m && m->type == MediaType::Video;
            if (m && !linkedToVideo)
                add(TemplateInputChoice::Kind::Music, m->id, QStringLiteral("Music"), m->displayName(), true);
            continue;
        }
        if (c->kind == ClipKind::Text) {
            const QString text = c->content.value("text").toString();
            add(TemplateInputChoice::Kind::Text, c->id, QStringLiteral("Text %1 (\"%2\")").arg(++texts).arg(shortText(text)),
                text, true);
        } else if (c->kind == ClipKind::Media) {
            const MediaItem* m = project.findMedia(c->mediaId);
            if (!m || m->type == MediaType::Audio)
                continue;
            const bool video = m->type == MediaType::Video;
            add(video ? TemplateInputChoice::Kind::Video : TemplateInputChoice::Kind::Picture, m->id,
                video ? QStringLiteral("Video %1").arg(++videos) : QStringLiteral("Picture %1").arg(++pictures),
                m->displayName(), true);
        }
        for (const QString& col : contentColours(*c)) {
            if (!index.contains(col))
                ++colours;
            // The first few colours are inputs by default; the rest stay as they are.
            add(TemplateInputChoice::Kind::Colour, col, QStringLiteral("Colour %1").arg(colours), col, colours <= 4);
        }
    }
    return out;
}

QJsonObject buildTemplate(const Project& project, const TemplateBuildSpec& spec, QStringList* warnings, QString* error)
{
    const Timeline* tl = project.timeline();
    if (tl->duration() <= 0) {
        if (error) *error = QStringLiteral("The timeline is empty.");
        return {};
    }
    // Slots
    QJsonArray slotList;
    QHash<QString, QString> textSlot, mediaSlot, colourSlot; // key -> slot id
    QString musicSlot;
    QSet<QString> usedIds;
    auto slotId = [&](const QString& base) {
        QString id = base;
        for (int n = 2; usedIds.contains(id); ++n)
            id = base + QString::number(n);
        usedIds.insert(id);
        return id;
    };
    int t = 0, p = 0, v = 0, c = 0;
    for (const TemplateInputChoice& in : spec.inputs) {
        QJsonObject s;
        switch (in.kind) {
        case TemplateInputChoice::Kind::Text:
            if (!in.editable)
                continue;
            s = {{"id", slotId(QStringLiteral("text%1").arg(++t))}, {"type", "text"}, {"default", in.current}};
            textSlot.insert(in.key, s.value("id").toString());
            break;
        case TemplateInputChoice::Kind::Picture:
        case TemplateInputChoice::Kind::Video: {
            const bool video = in.kind == TemplateInputChoice::Kind::Video;
            s = {{"id", slotId(video ? QStringLiteral("video%1").arg(++v) : QStringLiteral("picture%1").arg(++p))},
                 {"type", video ? "media" : "image"},
                 {"required", true}};
            mediaSlot.insert(in.key, s.value("id").toString());
            break;
        }
        case TemplateInputChoice::Kind::Colour:
            if (!in.editable)
                continue;
            s = {{"id", slotId(QStringLiteral("colour%1").arg(++c))}, {"type", "color"}, {"default", in.current}};
            colourSlot.insert(in.key.toLower(), QStringLiteral("{{%1}}").arg(s.value("id").toString()));
            break;
        case TemplateInputChoice::Kind::Music:
            if (!musicSlot.isEmpty()) {
                if (warnings) *warnings << QStringLiteral("Only one music track is kept (\"%1\" is left out).").arg(in.current);
                continue;
            }
            s = {{"id", slotId(QStringLiteral("music"))}, {"type", "audio"}};
            musicSlot = s.value("id").toString();
            break;
        }
        s["label"] = in.label.isEmpty() ? s.value("id").toString() : in.label;
        slotList.append(s);
    }

    // Layers: one template layer per video track (bottom to top).
    QJsonArray layers;
    int order = 0;
    QSet<QString> linkedAudio; // linkIds that have an audio part
    for (const Track& tr : tl->tracks())
        if (tr.type == TrackType::Audio)
            for (const Clip& cl : tr.clips)
                if (!cl.linkId.isEmpty())
                    linkedAudio.insert(cl.linkId);
    for (const Track& tr : tl->tracks()) {
        if (tr.type != TrackType::Video)
            continue;
        const int layer = order++;
        if (tr.hidden)
            continue;
        for (const Clip& cl : tr.clips) {
            QJsonObject content = cl.content;
            if (cl.kind == ClipKind::Text) {
                const QString text = content.value("text").toString();
                const auto it = textSlot.constFind(cl.id);
                content["text"] = it != textSlot.constEnd() ? QStringLiteral("{{%1}}").arg(*it) : escapeBraces(text);
            }
            QJsonObject j{{"kind", int(cl.kind)},
                          {"sourceIn", QString::number(cl.sourceIn)},
                          {"speed", cl.speed},
                          {"reversed", cl.reversed},
                          {"enabled", cl.enabled},
                          {"content", replaceColours(content, colourSlot)},
                          {"look", replaceColours(cl.look, colourSlot)},
                          {"props", propertiesToJson(cl.props)}};
            if (!cl.parentId.isEmpty())
                j["parent"] = cl.parentId;
            QJsonObject l{{"kind", "clip"},
                          {"layer", layer},
                          {"ref", cl.id},
                          {"start", time::toSeconds(cl.start)},
                          {"duration", time::toSeconds(cl.duration)},
                          {"clip", j}};
            if (cl.kind == ClipKind::Media) {
                const auto it = mediaSlot.constFind(cl.mediaId);
                if (it == mediaSlot.constEnd()) {
                    if (warnings) *warnings << QStringLiteral("A layer with missing media was left out.");
                    continue;
                }
                l["media"] = QStringLiteral("{{%1}}").arg(*it);
                if (!cl.linkId.isEmpty() && linkedAudio.contains(cl.linkId))
                    l["audio"] = true;
            }
            layers.append(l);
        }
    }
    if (layers.isEmpty()) {
        if (error) *error = QStringLiteral("There are no picture layers to save.");
        return {};
    }
    const ProjectSettings& ps = project.settings();
    QJsonObject tpl{{"format", "MotionForgeTemplate"},
                    {"version", 1},
                    {"id", templateIdFor(spec.name)},
                    {"name", spec.name.trimmed().isEmpty() ? QStringLiteral("My Template") : spec.name.trimmed()},
                    {"category", spec.category.trimmed().isEmpty() ? QStringLiteral("My Templates") : spec.category.trimmed()},
                    {"description", spec.description},
                    {"canvas", QJsonObject{{"width", ps.width}, {"height", ps.height}}},
                    {"fps", int(std::lround(ps.frameRate.toDouble()))},
                    {"grade", "none"},
                    {"createdFrom", "timeline"},
                    {"slots", slotList},
                    {"sections", QJsonArray{QJsonObject{{"name", "main"},
                                                        {"duration", time::toSeconds(tl->duration())},
                                                        {"layers", layers}}}}};
    return tpl;
}

QString saveUserTemplate(const QJsonObject& tpl, const QString& dir, QString* error)
{
    if (!QDir().mkpath(dir)) {
        if (error) *error = QStringLiteral("Cannot create the folder %1").arg(QDir::toNativeSeparators(dir));
        return {};
    }
    const QString path = QDir(dir).filePath(tpl.value("id").toString() + QStringLiteral(".mftemplate.json"));
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return {};
    }
    f.write(QJsonDocument(tpl).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return {};
    }
    return path;
}

bool saveTemplateDetails(const QString& path, const QString& name, const QString& category, const QString& description,
                         const QVector<TemplateSlot>& inputs, QString* error)
{
    QFile f(path);
    if (path.startsWith(QLatin1Char(':')) || !f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Only your own templates can be changed (make a copy first).");
        return false;
    }
    QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    if (o.value("format").toString() != QLatin1String("MotionForgeTemplate")) {
        if (error) *error = QStringLiteral("Not a MotionForge template.");
        return false;
    }
    if (!name.trimmed().isEmpty())
        o["name"] = name.trimmed();
    o["category"] = category.trimmed().isEmpty() ? QStringLiteral("My Templates") : category.trimmed();
    o["description"] = description;
    QJsonArray list = o.value("slots").toArray();
    for (int i = 0; i < list.size(); ++i) {
        QJsonObject so = list[i].toObject();
        for (const TemplateSlot& s : inputs)
            if (s.id == so.value("id").toString()) {
                so["label"] = s.label.isEmpty() ? s.id : s.label;
                if (s.defaultValue.isEmpty())
                    so.remove("default");
                else
                    so["default"] = s.defaultValue;
                so["required"] = s.required;
            }
        list[i] = so;
    }
    o["slots"] = list;
    QString err;
    if (TemplateDef::fromJson(o, &err).id.isEmpty()) {
        if (error) *error = err;
        return false;
    }
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        if (error) *error = out.errorString();
        return false;
    }
    out.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    if (!out.commit()) {
        if (error) *error = out.errorString();
        return false;
    }
    return true;
}

QString copyTemplateToUser(const TemplateDef& tpl, const QString& dir, QString* error)
{
    QJsonObject o = tpl.json;
    // A new id (never overrides the original), a name that says it's a copy.
    const QString base = templateIdFor(tpl.name + QStringLiteral(" copy"));
    QString id = base;
    for (int n = 2; QFileInfo::exists(QDir(dir).filePath(id + QStringLiteral(".mftemplate.json"))); ++n)
        id = base + QStringLiteral("-%1").arg(n);
    o["id"] = id;
    o["name"] = tpl.name + QStringLiteral(" (copy)");
    if (o.value("category").toString().isEmpty())
        o["category"] = QStringLiteral("My Templates");
    return saveUserTemplate(o, dir, error);
}

} // namespace mf
