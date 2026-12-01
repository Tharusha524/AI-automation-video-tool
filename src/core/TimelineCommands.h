#pragma once
// Undoable timeline edits. Clip edits store the full before/after clip lists
// of the affected tracks, so undo restores the exact previous state.

#include "Timeline.h"
#include "UndoStack.h"

namespace mf {

class Project;

class EditClipsCommand : public Command {
public:
    EditClipsCommand(Timeline* timeline, QString text, edit::ClipLists before, edit::ClipLists after);
    QString text() const override { return m_text; }
    void redo() override;
    void undo() override;

private:
    void apply(const edit::ClipLists& lists);
    Timeline* m_timeline;
    QString m_text;
    edit::ClipLists m_before;
    edit::ClipLists m_after;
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
bool moveClips(Project& project, const QStringList& clipIds, Flicks delta, const QHash<QString, QString>& trackMap);
bool trimClip(Project& project, const QString& clipId, edit::Edge edge, Flicks newEdgeTime, bool ripple);

} // namespace timeline_ops

} // namespace mf
