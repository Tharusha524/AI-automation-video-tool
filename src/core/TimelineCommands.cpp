#include "TimelineCommands.h"

#include "Project.h"
#include "ProjectCommands.h"

#include <limits>

#include <QSet>

namespace mf {

// ---------------------------------------------------------- EditClips
EditClipsCommand::EditClipsCommand(Timeline* timeline, QString text, edit::ClipLists before, edit::ClipLists after,
                                   QString mergeKey)
    : m_timeline(timeline)
    , m_text(std::move(text))
    , m_before(std::move(before))
    , m_after(std::move(after))
    , m_mergeKey(std::move(mergeKey))
{
}

int EditClipsCommand::mergeId() const
{
    return m_mergeKey.isEmpty() ? -1 : 1;
}

bool EditClipsCommand::mergeWith(const Command& next)
{
    const auto* n = dynamic_cast<const EditClipsCommand*>(&next);
    if (!n || n->m_mergeKey != m_mergeKey || n->m_timeline != m_timeline)
        return false;
    // Keep our "before", take the newest "after".
    for (auto it = n->m_after.cbegin(); it != n->m_after.cend(); ++it)
        m_after.insert(it.key(), it.value());
    return true;
}

void EditClipsCommand::apply(const edit::ClipLists& lists)
{
    for (auto it = lists.cbegin(); it != lists.cend(); ++it)
        m_timeline->replaceTrackClips(it.key(), it.value());
}

void EditClipsCommand::redo() { apply(m_after); }
void EditClipsCommand::undo() { apply(m_before); }

// ----------------------------------------------------------- AddTrack
AddTrackCommand::AddTrackCommand(Timeline* timeline, int index, Track track)
    : m_timeline(timeline), m_index(index), m_track(std::move(track))
{
}

QString AddTrackCommand::text() const { return QStringLiteral("Add Track %1").arg(m_track.name); }
void AddTrackCommand::redo() { m_timeline->insertTrack(m_index, m_track); }
void AddTrackCommand::undo()
{
    const int i = m_timeline->trackIndex(m_track.id);
    if (i >= 0)
        m_timeline->takeTrack(i);
}

// -------------------------------------------------------- RemoveTrack
RemoveTrackCommand::RemoveTrackCommand(Timeline* timeline, QString trackId)
    : m_timeline(timeline), m_trackId(std::move(trackId))
{
}

QString RemoveTrackCommand::text() const { return QStringLiteral("Delete Track %1").arg(m_track.name); }

void RemoveTrackCommand::redo()
{
    m_index = m_timeline->trackIndex(m_trackId);
    if (m_index >= 0)
        m_track = m_timeline->takeTrack(m_index);
}

void RemoveTrackCommand::undo()
{
    if (m_index >= 0)
        m_timeline->insertTrack(m_index, m_track);
}

// --------------------------------------------------------- TrackState
TrackStateCommand::TrackStateCommand(Timeline* timeline, QString trackId, bool muted, bool hidden, bool locked)
    : m_timeline(timeline), m_trackId(std::move(trackId)), m_new{muted, hidden, locked}, m_old{false, false, false}
{
    if (const Track* t = m_timeline->track(m_trackId)) {
        m_old[0] = t->muted;
        m_old[1] = t->hidden;
        m_old[2] = t->locked;
    }
}

void TrackStateCommand::redo() { m_timeline->setTrackState(m_trackId, m_new[0], m_new[1], m_new[2]); }
void TrackStateCommand::undo() { m_timeline->setTrackState(m_trackId, m_old[0], m_old[1], m_old[2]); }

// ====================================================== timeline_ops
namespace timeline_ops {

namespace {

bool pushIfChanged(Project& project, const QString& text, const edit::ClipLists& before, const edit::ClipLists& after)
{
    if (before == after)
        return false;
    project.undoStack()->push(std::make_unique<EditClipsCommand>(project.timeline(), text, before, after));
    return true;
}

// Keeps only clips on unlocked tracks.
QStringList editable(const Timeline& tl, const QStringList& clipIds)
{
    QStringList out;
    for (const QString& id : clipIds) {
        QString trackId;
        if (tl.findClip(id, &trackId) && !tl.track(trackId)->locked)
            out << id;
    }
    return out;
}

Flicks mediaLength(const Project& p, const QString& mediaId)
{
    const MediaItem* m = p.findMedia(mediaId);
    if (!m || m->type == MediaType::Image || m->type == MediaType::Vector)
        return 0; // stills can be any length
    return m->info.duration;
}

} // namespace

edit::ClipLists capture(const Timeline& tl, const QStringList& trackIds)
{
    edit::ClipLists lists;
    for (const Track& t : tl.tracks())
        if (trackIds.isEmpty() || trackIds.contains(t.id))
            lists.insert(t.id, t.clips);
    return lists;
}

QStringList addMedia(Project& project, const QString& mediaId, const QString& videoTrackId,
                     const QString& audioTrackId, Flicks start, Flicks stillDuration)
{
    const MediaItem* m = project.findMedia(mediaId);
    Timeline* tl = project.timeline();
    if (!m)
        return {};
    const bool isStill = m->type == MediaType::Image || m->type == MediaType::Vector;
    const Flicks length = isStill ? stillDuration : m->info.duration;
    if (length <= 0)
        return {};

    const bool wantVideo = m->info.hasVideo && !videoTrackId.isEmpty() && tl->track(videoTrackId) &&
                           !tl->track(videoTrackId)->locked;
    const bool wantAudio = m->info.hasAudio && !isStill && !audioTrackId.isEmpty() && tl->track(audioTrackId) &&
                           !tl->track(audioTrackId)->locked;
    if (!wantVideo && !wantAudio)
        return {};

    QStringList touched;
    if (wantVideo) touched << videoTrackId;
    if (wantAudio) touched << audioTrackId;
    const edit::ClipLists before = capture(*tl, touched);
    edit::ClipLists after = before;

    const QString link = (wantVideo && wantAudio) ? Timeline::newId() : QString();
    QStringList created;
    auto place = [&](const QString& trackId) {
        Clip c;
        c.id = Timeline::newId();
        c.mediaId = mediaId;
        c.start = std::max<Flicks>(0, start);
        c.duration = length;
        c.linkId = link;
        edit::overwrite(after[trackId], c);
        created << c.id;
    };
    if (wantVideo) place(videoTrackId);
    if (wantAudio) place(audioTrackId);

    pushIfChanged(project, QStringLiteral("Add \"%1\" to Timeline").arg(m->displayName()), before, after);
    return created;
}

bool deleteClips(Project& project, const QStringList& clipIds, bool ripple)
{
    const Timeline& tl = *project.timeline();
    const QStringList ids = editable(tl, tl.withLinked(clipIds));
    if (ids.isEmpty())
        return false;
    const edit::ClipLists before = capture(tl);
    edit::ClipLists after = before;
    edit::remove(after, ids, ripple);
    return pushIfChanged(project, ripple ? QStringLiteral("Ripple Delete") : QStringLiteral("Delete Clips"), before, after);
}

bool splitAt(Project& project, const QStringList& clipIds, Flicks at)
{
    const Timeline& tl = *project.timeline();
    const QStringList ids = editable(tl, tl.withLinked(clipIds));
    if (ids.isEmpty())
        return false;
    const edit::ClipLists before = capture(tl);
    edit::ClipLists after = before;
    edit::split(after, ids, at);
    return pushIfChanged(project, QStringLiteral("Split"), before, after);
}

int splitAtTimes(Project& project, const QStringList& clipIds, const QVector<Flicks>& times)
{
    const Timeline& tl = *project.timeline();
    QStringList ids = editable(tl, tl.withLinked(clipIds));
    if (ids.isEmpty() || times.isEmpty())
        return 0;
    const edit::ClipLists before = capture(tl);
    edit::ClipLists after = before;
    QVector<Flicks> sorted = times;
    std::sort(sorted.begin(), sorted.end());
    int cuts = 0;
    for (Flicks t : sorted) {
        const QStringList created = edit::split(after, ids, t); // right-hand pieces get new ids
        cuts += created.isEmpty() ? 0 : 1;
        ids += created;
    }
    return pushIfChanged(project, QStringLiteral("Split at Scene Changes"), before, after) ? cuts : 0;
}

QString addTrackWithClips(Project& project, const QString& name, const QVector<Clip>& clips, TrackType type)
{
    Timeline* tl = project.timeline();
    Track t;
    t.id = Timeline::newId();
    t.type = type;
    t.name = name;
    for (const Clip& c : clips)
        edit::overwrite(t.clips, c);
    int index = 0;
    for (int i = 0; i < tl->tracks().size(); ++i)
        if (type == TrackType::Audio || tl->tracks()[i].type == TrackType::Video)
            index = i + 1;
    project.undoStack()->push(std::make_unique<AddTrackCommand>(tl, index, t));
    return t.id;
}

bool moveClips(Project& project, const QStringList& clipIds, Flicks delta, const QHash<QString, QString>& trackMap)
{
    const Timeline& tl = *project.timeline();
    const QStringList ids = editable(tl, tl.withLinked(clipIds));
    if (ids.isEmpty())
        return false;
    // Target tracks must exist, be unlocked and of the same type.
    for (auto it = trackMap.cbegin(); it != trackMap.cend(); ++it) {
        const Track* from = tl.track(it.key());
        const Track* to = tl.track(it.value());
        if (!from || !to || to->locked || from->type != to->type)
            return false;
    }
    const edit::ClipLists before = capture(tl);
    edit::ClipLists after = before;
    edit::move(after, ids, delta, trackMap);
    return pushIfChanged(project, QStringLiteral("Move Clips"), before, after);
}

bool trimClip(Project& project, const QString& clipId, edit::Edge edge, Flicks newEdgeTime, bool ripple)
{
    const Timeline& tl = *project.timeline();
    const QStringList group = editable(tl, tl.withLinked({clipId}));
    if (!group.contains(clipId))
        return false;
    const Flicks minLen = time::frameDuration(project.settings().frameRate);

    const edit::ClipLists before = capture(tl);
    // Find the most restrictive edge position across the linked group so the
    // video and audio parts stay in sync.
    Flicks target = newEdgeTime;
    const Clip* primary = tl.findClip(clipId);
    const Flicks original = edge == edit::Edge::Start ? primary->start : primary->end();
    for (const QString& id : group) {
        QString trackId;
        const Clip* c = tl.findClip(id, &trackId);
        QVector<Clip> probe = before.value(trackId);
        const Flicks got = edit::trim(probe, id, edge, target, mediaLength(project, c->mediaId), minLen, ripple);
        // Keep the value closest to the original edge (most restrictive).
        if (std::abs(got - original) < std::abs(target - original))
            target = got;
    }
    edit::ClipLists after = before;
    for (const QString& id : group) {
        QString trackId;
        const Clip* c = tl.findClip(id, &trackId);
        edit::trim(after[trackId], id, edge, target, mediaLength(project, c->mediaId), minLen, ripple);
    }
    return pushIfChanged(project, QStringLiteral("Trim"), before, after);
}

namespace {
// Property of a clip, created with its proper default (e.g. scale = 100 %).
Property& propRef(Clip& clip, const QString& name)
{
    auto it = clip.props.find(name);
    if (it == clip.props.end()) {
        Property p;
        p.value = prop::defaultValue(name);
        it = clip.props.insert(name, p);
    }
    return it.value();
}
} // namespace

bool updateClip(Project& project, const QString& clipId, const std::function<void(Clip&)>& mutate,
                const QString& text, const QString& mergeKey)
{
    const Timeline& tl = *project.timeline();
    QString trackId;
    if (!tl.findClip(clipId, &trackId) || tl.track(trackId)->locked)
        return false;
    const edit::ClipLists before = capture(tl, {trackId});
    edit::ClipLists after = before;
    for (Clip& c : after[trackId])
        if (c.id == clipId)
            mutate(c);
    if (before == after)
        return false;
    project.undoStack()->push(
        std::make_unique<EditClipsCommand>(project.timeline(), text, before, after, mergeKey));
    return true;
}

int updateClips(Project& project, const QStringList& clipIds, const std::function<void(Clip&)>& mutate,
                const QString& text)
{
    const Timeline& tl = *project.timeline();
    QStringList tracks;
    for (const QString& id : clipIds) {
        QString trackId;
        if (tl.findClip(id, &trackId) && !tl.track(trackId)->locked && !tracks.contains(trackId))
            tracks << trackId;
    }
    if (tracks.isEmpty())
        return 0;
    const edit::ClipLists before = capture(tl, tracks);
    edit::ClipLists after = before;
    int changed = 0;
    for (auto it = after.begin(); it != after.end(); ++it)
        for (Clip& c : it.value())
            if (clipIds.contains(c.id)) {
                const Clip old = c;
                mutate(c);
                changed += !(old == c);
            }
    if (changed == 0)
        return 0;
    project.undoStack()->push(std::make_unique<EditClipsCommand>(project.timeline(), text, before, after));
    return changed;
}

bool setProperty(Project& project, const QString& clipId, const QString& name, Flicks t, double value, bool merge)
{
    const Clip* c = project.timeline()->findClip(clipId);
    if (!c)
        return false;
    const Flicks st = c->sourceTime(t);
    return updateClip(
        project, clipId,
        [&](Clip& clip) {
            Property& p = propRef(clip, name);
            if (p.animated())
                p.setKey(st, value);
            else
                p.value = value;
        },
        QStringLiteral("Change %1").arg(prop::displayName(name)), merge ? clipId + QLatin1Char('/') + name : QString());
}

bool setProperties(Project& project, const QString& clipId, const QMap<QString, double>& values, Flicks t,
                   const QString& mergeKey)
{
    const Clip* c = project.timeline()->findClip(clipId);
    if (!c)
        return false;
    const Flicks st = c->sourceTime(t);
    return updateClip(
        project, clipId,
        [&](Clip& clip) {
            for (auto it = values.cbegin(); it != values.cend(); ++it) {
                Property& p = propRef(clip, it.key());
                if (p.animated())
                    p.setKey(st, it.value());
                else
                    p.value = it.value();
            }
        },
        QStringLiteral("Transform"), mergeKey);
}

bool setAnimated(Project& project, const QString& clipId, const QString& name, Flicks t, bool animated)
{
    const Clip* c = project.timeline()->findClip(clipId);
    if (!c)
        return false;
    const Flicks st = c->sourceTime(t);
    const double current = c->value(name, t);
    return updateClip(
        project, clipId,
        [&](Clip& clip) {
            Property& p = propRef(clip, name);
            if (animated && !p.animated()) {
                p.setKey(st, current);
            } else if (!animated) {
                p.keys.clear();
                p.value = current;
            }
        },
        animated ? QStringLiteral("Animate %1").arg(prop::displayName(name))
                 : QStringLiteral("Stop Animating %1").arg(prop::displayName(name)));
}

bool toggleKeyframe(Project& project, const QString& clipId, const QString& name, Flicks t)
{
    const Clip* c = project.timeline()->findClip(clipId);
    if (!c)
        return false;
    const Flicks st = c->sourceTime(t);
    const double current = c->value(name, t);
    return updateClip(
        project, clipId,
        [&](Clip& clip) {
            Property& p = propRef(clip, name);
            if (!p.removeKeyAt(st)) {
                if (!p.animated())
                    p.value = current;
                p.setKey(st, current);
            }
        },
        QStringLiteral("Keyframe %1").arg(prop::displayName(name)));
}

bool setKeyEasing(Project& project, const QString& clipId, const QString& name, int keyIndex, const Easing& e)
{
    return updateClip(
        project, clipId,
        [&](Clip& clip) {
            Property& p = propRef(clip, name);
            if (keyIndex >= 0 && keyIndex < p.keys.size())
                p.keys[keyIndex].out = e;
        },
        QStringLiteral("Set Easing (%1)").arg(e.name()));
}

bool moveKey(Project& project, const QString& clipId, const QString& name, int keyIndex, Flicks newSourceTime,
             double newValue, bool merge)
{
    return updateClip(
        project, clipId,
        [&](Clip& clip) {
            Property& p = propRef(clip, name);
            if (keyIndex < 0 || keyIndex >= p.keys.size())
                return;
            // Keep keyframe order: a key can't pass its neighbours.
            const Flicks lo = keyIndex > 0 ? p.keys[keyIndex - 1].time + 1 : std::numeric_limits<Flicks>::min() / 4;
            const Flicks hi = keyIndex + 1 < p.keys.size() ? p.keys[keyIndex + 1].time - 1
                                                           : std::numeric_limits<Flicks>::max() / 4;
            p.keys[keyIndex].time = std::clamp(newSourceTime, lo, hi);
            p.keys[keyIndex].value = newValue;
        },
        QStringLiteral("Move Keyframe"), merge ? QStringLiteral("key/") + clipId + name + QString::number(keyIndex) : QString());
}

bool setSpeed(Project& project, const QString& clipId, double speed)
{
    const Timeline& tl = *project.timeline();
    const QStringList group = editable(tl, tl.withLinked({clipId}));
    if (group.isEmpty())
        return false;
    const Flicks frame = time::frameDuration(project.settings().frameRate);
    const edit::ClipLists before = capture(tl);
    edit::ClipLists after = before;
    for (auto it = after.begin(); it != after.end(); ++it)
        for (const QString& id : group)
            edit::setSpeed(it.value(), id, speed, frame);
    // Linked clips must end together: use the shortest result.
    Flicks shortest = std::numeric_limits<Flicks>::max();
    for (const auto& list : std::as_const(after))
        for (const Clip& c : list)
            if (group.contains(c.id))
                shortest = std::min(shortest, c.duration);
    for (auto& list : after)
        for (Clip& c : list)
            if (group.contains(c.id))
                c.duration = shortest;
    return pushIfChanged(project, QStringLiteral("Change Speed"), before, after);
}

bool setReversed(Project& project, const QString& clipId, bool reversed)
{
    const Timeline& tl = *project.timeline();
    const QStringList group = editable(tl, tl.withLinked({clipId}));
    if (group.isEmpty())
        return false;
    const edit::ClipLists before = capture(tl);
    edit::ClipLists after = before;
    for (auto it = after.begin(); it != after.end(); ++it)
        for (const QString& id : group)
            edit::setReversed(it.value(), id, reversed);
    return pushIfChanged(project, reversed ? QStringLiteral("Reverse") : QStringLiteral("Play Forward"), before, after);
}

bool updateLook(Project& project, const QString& clipId, const std::function<void(QJsonObject&)>& change,
                const QString& text, const QString& mergeKey)
{
    return updateClip(
        project, clipId,
        [&](Clip& c) {
            QJsonObject o = c.look;
            change(o);
            c.look = o;
        },
        text, mergeKey);
}

bool setParent(Project& project, const QString& clipId, const QString& parentId)
{
    const Timeline& tl = *project.timeline();
    QString trackId;
    const Clip* c = tl.findClip(clipId, &trackId);
    if (!c || tl.track(trackId)->type != TrackType::Video)
        return false;
    if (!parentId.isEmpty()) {
        QString parentTrack;
        if (parentId == clipId || !tl.findClip(parentId, &parentTrack) || tl.track(parentTrack)->type != TrackType::Video)
            return false;
        // Walk up from the new parent: reaching clipId would create a cycle.
        QString cur = parentId;
        for (int guard = 0; !cur.isEmpty() && guard < 256; ++guard) {
            if (cur == clipId)
                return false;
            const Clip* pc = tl.findClip(cur);
            cur = pc ? pc->parentId : QString();
        }
    }
    return updateClip(project, clipId, [&](Clip& clip) { clip.parentId = parentId; },
                      parentId.isEmpty() ? QStringLiteral("Remove Parent") : QStringLiteral("Set Parent"));
}

QString addGenerated(Project& project, ClipKind kind, const QJsonObject& content, Flicks start, Flicks duration,
                     const QString& trackId)
{
    Timeline* tl = project.timeline();
    Clip c;
    c.id = Timeline::newId();
    c.kind = kind;
    c.content = content;
    c.start = std::max<Flicks>(0, start);
    c.duration = std::max<Flicks>(time::frameDuration(project.settings().frameRate), duration);

    // Pick a track: the requested one, else the topmost unlocked video track
    // that is free over the clip's range, else a new track on top.
    QString target = trackId;
    if (target.isEmpty()) {
        const auto& tracks = tl->tracks();
        for (int i = int(tracks.size()) - 1; i >= 0 && target.isEmpty(); --i) {
            const Track& t = tracks[i];
            if (t.type != TrackType::Video || t.locked)
                continue;
            bool free = true;
            for (const Clip& o : t.clips)
                if (o.start < c.end() && o.end() > c.start)
                    free = false;
            if (free)
                target = t.id;
        }
    }
    auto macro = std::make_unique<MacroCommand>(QStringLiteral("Add %1").arg(clipKindName(kind)));
    edit::ClipLists before;
    if (target.isEmpty()) {
        // No free track: add one on top. Undo removes the track together
        // with the clip (the clip edit has no "before" for this new track).
        Track t;
        t.id = Timeline::newId();
        t.type = TrackType::Video;
        t.name = QStringLiteral("V%1").arg(tl->trackIds(TrackType::Video).size() + 1);
        int index = 0;
        for (int i = 0; i < tl->tracks().size(); ++i)
            if (tl->tracks()[i].type == TrackType::Video)
                index = i + 1;
        target = t.id;
        macro->add(std::make_unique<AddTrackCommand>(tl, index, t));
    } else {
        before = capture(*tl, {target});
    }
    edit::ClipLists after = before;
    edit::overwrite(after[target], c);
    macro->add(std::make_unique<EditClipsCommand>(tl, QString(), before, after));
    project.undoStack()->push(std::move(macro));
    return c.id;
}

} // namespace timeline_ops
} // namespace mf
