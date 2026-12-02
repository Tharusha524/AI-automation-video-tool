#pragma once
// Undoable timeline edits. Clip edits store the full before/after clip lists
// of the affected tracks, so undo restores the exact previous state.

#include "Timeline.h"
#include "UndoStack.h"

#include <functional>

namespace mf {

class Project;

class EditClipsCommand : public Command {
public:
    // mergeKey: consecutive commands with the same non-empty key (e.g.
    // "clipId/position.x") collapse into one undo step.
    EditClipsCommand(Timeline* timeline, QString text, edit::ClipLists before, edit::ClipLists after,
                     QString mergeKey = {});
    QString text() const override { return m_text; }
    void redo() override;
    void undo() override;
    int mergeId() const override;
    bool mergeWith(const Command& next) override;

private:
    void apply(const edit::ClipLists& lists);
    Timeline* m_timeline;
    QString m_text;
    edit::ClipLists m_before;
    edit::ClipLists m_after;
    QString m_mergeKey;
};

class AddTrackCommand : public Command {
public:
    AddTrackCommand(Timeline* timeline, int index, Track track);
    QString text() const override;
    void redo() override;
    void undo() override;

private:
    Timeline* m_timeline;
    int m_index;
    Track m_track;
};

class RemoveTrackCommand : public Command {
public:
    RemoveTrackCommand(Timeline* timeline, QString trackId);
    QString text() const override;
    void redo() override;
    void undo() override;

private:
    Timeline* m_timeline;
    QString m_trackId;
    int m_index = -1;
    Track m_track;
};

// Replaces all tracks (used by the template generator: one undo step).
class ReplaceTracksCommand : public Command {
public:
    ReplaceTracksCommand(Timeline* timeline, QString text, QVector<Track> after)
        : m_timeline(timeline), m_text(std::move(text)), m_before(timeline->tracks()), m_after(std::move(after))
    {
    }
    QString text() const override { return m_text; }
    void redo() override { m_timeline->setTracks(m_after); }
    void undo() override { m_timeline->setTracks(m_before); }

private:
    Timeline* m_timeline;
    QString m_text;
    QVector<Track> m_before;
    QVector<Track> m_after;
};

class TrackStateCommand : public Command {
public:
    TrackStateCommand(Timeline* timeline, QString trackId, bool muted, bool hidden, bool locked);
    QString text() const override { return QStringLiteral("Change Track"); }
    void redo() override;
    void undo() override;

private:
    Timeline* m_timeline;
    QString m_trackId;
    bool m_new[3];
    bool m_old[3];
};

// High-level editing helpers used by the UI. Each returns false (and pushes
// nothing) when the edit would not change anything.
namespace timeline_ops {

// Capture the current clip lists of the given tracks (all if empty).
edit::ClipLists capture(const Timeline& tl, const QStringList& trackIds = {});

// Adds a media item at `start`: video files with audio become a linked
// video + audio clip pair. Stills get `stillDuration`.
QStringList addMedia(Project& project, const QString& mediaId, const QString& videoTrackId,
                     const QString& audioTrackId, Flicks start, Flicks stillDuration);

bool deleteClips(Project& project, const QStringList& clipIds, bool ripple);
bool splitAt(Project& project, const QStringList& clipIds, Flicks at);
// Splits the clips at every time in `times` (one undo step). Returns the
// number of cuts made.
int splitAtTimes(Project& project, const QStringList& clipIds, const QVector<Flicks>& times);
// Adds a track holding these clips (one undo step): a video track goes on
// top of the other video tracks, an audio track below all tracks.
QString addTrackWithClips(Project& project, const QString& name, const QVector<Clip>& clips,
                          TrackType type = TrackType::Video);
bool moveClips(Project& project, const QStringList& clipIds, Flicks delta, const QHash<QString, QString>& trackMap);
bool trimClip(Project& project, const QString& clipId, edit::Edge edge, Flicks newEdgeTime, bool ripple);

// Applies `mutate` to one clip as an undoable edit.
bool updateClip(Project& project, const QString& clipId, const std::function<void(Clip&)>& mutate,
                const QString& text, const QString& mergeKey = {});

// Applies `mutate(clip)` to several clips as ONE undoable edit (locked
// tracks are skipped). Returns the number of clips changed.
int updateClips(Project& project, const QStringList& clipIds, const std::function<void(Clip&)>& mutate,
                const QString& text);

// Sets a property at timeline time t: a keyframe if the property is
// animated, otherwise the static value.
bool setProperty(Project& project, const QString& clipId, const QString& name, Flicks t, double value,
                 bool merge = true);
// Sets several properties at once as one undoable edit (on-canvas dragging).
bool setProperties(Project& project, const QString& clipId, const QMap<QString, double>& values, Flicks t,
                   const QString& mergeKey);
// Turns animation on (keyframe at t with the current value) or off (keeps
// the value at t as the static value).
bool setAnimated(Project& project, const QString& clipId, const QString& name, Flicks t, bool animated);
// Adds or removes the keyframe at t.
bool toggleKeyframe(Project& project, const QString& clipId, const QString& name, Flicks t);
bool setKeyEasing(Project& project, const QString& clipId, const QString& name, int keyIndex, const Easing& e);
bool moveKey(Project& project, const QString& clipId, const QString& name, int keyIndex, Flicks newSourceTime,
             double newValue, bool merge = true);

// Speed (percent stays content-preserving: the duration changes) and
// reverse; both apply to the linked video+audio pair.
bool setSpeed(Project& project, const QString& clipId, double speed);
bool setReversed(Project& project, const QString& clipId, bool reversed);
// Edits the clip's look (effects, masks, blend, transitions...) as JSON.
bool updateLook(Project& project, const QString& clipId, const std::function<void(QJsonObject&)>& change,
                const QString& text, const QString& mergeKey = {});

// Parenting: the child's transform is applied inside the parent's. Refuses
// cycles and non-video clips.
bool setParent(Project& project, const QString& clipId, const QString& parentId);

// Adds a text / shape / solid layer at `start` on `trackId`, or on the
// topmost video track with free space (a new track is added if needed).
QString addGenerated(Project& project, ClipKind kind, const QJsonObject& content, Flicks start, Flicks duration,
                     const QString& trackId = {});

} // namespace timeline_ops

} // namespace mf
