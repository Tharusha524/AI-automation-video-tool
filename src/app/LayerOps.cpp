#include "LayerOps.h"

#include "Effects.h"
#include "Project.h"
#include "TimelineCommands.h"

namespace mf::layer_ops {

namespace {
bool editLook(Project& project, const QString& clipId, const QString& text,
              const std::function<void(Clip&, LayerLook&)>& change)
{
    return timeline_ops::updateClip(
        project, clipId,
        [&](Clip& c) {
            LayerLook look = LayerLook::fromJson(c.look);
            change(c, look);
            c.look = look.toJson();
        },
        text);
}

QString shortUid()
{
    return Timeline::newId().left(8);
}
} // namespace

QString addEffect(Project& project, const QString& clipId, const QString& type)
{
    const EffectDef* def = findEffect(type);
    if (!def)
        return {};
    const QString uid = shortUid();
    const bool ok = editLook(project, clipId, QStringLiteral("Add %1").arg(def->name), [&](Clip& c, LayerLook& look) {
        EffectRef e;
        e.uid = uid;
        e.type = type;
        for (const SettingDef& s : def->settings)
            e.settings[s.key] = s.def;
        look.effects.push_back(e);
        // Store the defaults so the inspector and the renderer agree.
        for (const ParamDef& p : def->params) {
            Property prop;
            prop.value = p.def;
            c.props.insert(effectPropertyName(uid, p.key), prop);
        }
    });
    return ok ? uid : QString();
}

bool removeEffect(Project& project, const QString& clipId, const QString& uid)
{
    return editLook(project, clipId, QStringLiteral("Remove Effect"), [&](Clip& c, LayerLook& look) {
        look.effects.removeIf([&](const EffectRef& e) { return e.uid == uid; });
        const QString prefix = QStringLiteral("fx.%1.").arg(uid);
        for (auto it = c.props.begin(); it != c.props.end();)
            it = it.key().startsWith(prefix) ? c.props.erase(it) : std::next(it);
    });
}

bool moveEffect(Project& project, const QString& clipId, const QString& uid, int delta)
{
    return editLook(project, clipId, QStringLiteral("Reorder Effects"), [&](Clip&, LayerLook& look) {
        for (int i = 0; i < look.effects.size(); ++i)
            if (look.effects[i].uid == uid) {
                const int j = std::clamp(i + delta, 0, int(look.effects.size()) - 1);
                look.effects.move(i, j);
                return;
            }
    });
}

bool setEffectEnabled(Project& project, const QString& clipId, const QString& uid, bool enabled)
{
    return editLook(project, clipId, enabled ? QStringLiteral("Enable Effect") : QStringLiteral("Disable Effect"),
                    [&](Clip&, LayerLook& look) {
                        for (EffectRef& e : look.effects)
                            if (e.uid == uid)
                                e.enabled = enabled;
                    });
}

bool setEffectSetting(Project& project, const QString& clipId, const QString& uid, const QString& key,
                      const QJsonValue& value)
{
    return editLook(project, clipId, QStringLiteral("Change Effect"), [&](Clip&, LayerLook& look) {
        for (EffectRef& e : look.effects)
            if (e.uid == uid)
                e.settings[key] = value;
    });
}

QString addMask(Project& project, const QString& clipId, MaskRef::Shape shape, QSizeF size)
{
    const QString uid = shortUid();
    const bool ok = editLook(project, clipId, QStringLiteral("Add Mask"), [&](Clip& c, LayerLook& look) {
        MaskRef m;
        m.uid = uid;
        m.shape = shape;
        look.masks.push_back(m);
        const std::pair<const char*, double> init[] = {{"x", 0},        {"y", 0},       {"w", size.width()},
                                                       {"h", size.height()}, {"rotation", 0}, {"feather", 0},
                                                       {"opacity", 100}};
        for (const auto& [k, v] : init) {
            Property p;
            p.value = v;
            c.props.insert(maskPropertyName(uid, QString::fromLatin1(k)), p);
        }
    });
    return ok ? uid : QString();
}

bool removeMask(Project& project, const QString& clipId, const QString& uid)
{
    return editLook(project, clipId, QStringLiteral("Remove Mask"), [&](Clip& c, LayerLook& look) {
        look.masks.removeIf([&](const MaskRef& m) { return m.uid == uid; });
        const QString prefix = QStringLiteral("mask.%1.").arg(uid);
        for (auto it = c.props.begin(); it != c.props.end();)
            it = it.key().startsWith(prefix) ? c.props.erase(it) : std::next(it);
    });
}

bool setMaskOptions(Project& project, const QString& clipId, const QString& uid, MaskRef::Mode mode, bool invert)
{
    return editLook(project, clipId, QStringLiteral("Change Mask"), [&](Clip&, LayerLook& look) {
        for (MaskRef& m : look.masks)
            if (m.uid == uid) {
                m.mode = mode;
                m.invert = invert;
            }
    });
}

bool setTransition(Project& project, const QString& clipId, bool in, const TransitionRef& t)
{
    return editLook(project, clipId, in ? QStringLiteral("Set In Transition") : QStringLiteral("Set Out Transition"),
                    [&](Clip& c, LayerLook& look) {
                        TransitionRef r = t;
                        r.duration = std::min(r.duration, c.duration); // never longer than the clip
                        (in ? look.in : look.out) = r;
                    });
}

bool setBlend(Project& project, const QString& clipId, BlendMode m)
{
    return editLook(project, clipId, QStringLiteral("Blend Mode"), [&](Clip&, LayerLook& l) { l.blend = m; });
}

bool setMatte(Project& project, const QString& clipId, MatteMode m)
{
    return editLook(project, clipId, QStringLiteral("Track Matte"), [&](Clip&, LayerLook& l) { l.matte = m; });
}

bool setMotionBlur(Project& project, const QString& clipId, bool on)
{
    return editLook(project, clipId, QStringLiteral("Motion Blur"), [&](Clip&, LayerLook& l) { l.motionBlur = on; });
}

bool set3D(Project& project, const QString& clipId, bool on)
{
    return editLook(project, clipId, QStringLiteral("3D Layer"), [&](Clip&, LayerLook& l) { l.is3D = on; });
}

} // namespace mf::layer_ops
