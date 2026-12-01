#include "TimelineCommands.h"

#include "Project.h"

#include <QSet>

namespace mf {

// ---------------------------------------------------------- EditClips
EditClipsCommand::EditClipsCommand(Timeline* timeline, QString text, edit::ClipLists before, edit::ClipLists after)
    : m_timeline(timeline), m_text(std::move(text)), m_before(std::move(before)), m_after(std::move(after))
{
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

} // namespace timeline_ops
} // namespace mf
