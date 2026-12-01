#pragma once
// Timeline (sequence) model: ordered tracks containing non-overlapping clips.
//
// Video tracks are composited in list order (later video track = on top).
// All times are in flicks. A clip shows the media range
// [sourceIn, sourceIn + duration) at timeline range [start, start + duration).

#include "Flicks.h"
#include "LayerContent.h"

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVector>

namespace mf {

enum class TrackType { Video = 0, Audio = 1 };

struct Clip {
    QString id;
    QString mediaId;    // empty for generated layers (text, shapes, solids)
    Flicks start = 0;
    Flicks duration = 0;
    Flicks sourceIn = 0;
    QString linkId;     // video+audio parts of one file share a linkId
    bool enabled = true;
    ClipKind kind = ClipKind::Media;
    QJsonObject content; // TextStyle / ShapeStyle / SolidStyle as JSON
    PropertyMap props;   // animatable properties (transform, opacity, ...)
    QString parentId;    // transform parent (another video clip), or empty

    Flicks end() const { return start + duration; }
    bool contains(Flicks t) const { return t >= start && t < end(); }
    // Converts timeline time to this clip's source time (keyframe time base).
    Flicks sourceTime(Flicks t) const { return t - start + sourceIn; }
    double value(const QString& name, Flicks t) const { return propertyValue(props, name, sourceTime(t)); }
    friend bool operator==(const Clip&, const Clip&) = default;
};

struct Track {
    QString id;
    TrackType type = TrackType::Video;
    QString name;
    bool muted = false;   // audio tracks
    bool hidden = false;  // video tracks
    bool locked = false;
    QVector<Clip> clips;  // sorted by start, never overlapping

    friend bool operator==(const Track&, const Track&) = default;
};

// Immutable copy used by background threads (rendering, audio mixing).
struct TimelineSnapshot {
    QVector<Track> tracks;
    quint64 revision = 0;
    Flicks duration = 0;
};

class Timeline : public QObject {
    Q_OBJECT
public:
    explicit Timeline(QObject* parent = nullptr);

    const QVector<Track>& tracks() const { return m_tracks; }
    int trackIndex(const QString& trackId) const;
    const Track* track(const QString& trackId) const;
    const Clip* findClip(const QString& clipId, QString* trackId = nullptr) const;
    QStringList trackIds(TrackType type) const;
    Flicks duration() const;
    quint64 revision() const { return m_revision; }
    TimelineSnapshot snapshot() const;

    // Clip ids sharing a link with any of `clipIds` (includes the input ids).
    QStringList withLinked(const QStringList& clipIds) const;

    // ---- mutation (used by commands; each call emits changed()) ----------
    void setTracks(const QVector<Track>& tracks);
    void insertTrack(int index, const Track& track);
    Track takeTrack(int index);
    void replaceTrackClips(const QString& trackId, const QVector<Clip>& clips);
    void setTrackState(const QString& trackId, bool muted, bool hidden, bool locked);
    void setTrackName(const QString& trackId, const QString& name);

    static QVector<Track> defaultTracks();
    static QString newId();

signals:
    void changed();

private:
    void touch();

    QVector<Track> m_tracks;
    quint64 m_revision = 1;
};

// --------------------------------------------------------------------------
// Pure edit operations. They work on copies of track clip lists and never
// touch the Timeline directly, which makes them easy to test and undo.
namespace edit {

using ClipLists = QHash<QString, QVector<Clip>>; // trackId -> clips

// Places `clip` on `clips`, overwriting (trimming / splitting / removing)
// whatever was in its time range. Result stays sorted and non-overlapping.
void overwrite(QVector<Clip>& clips, const Clip& clip);

// Removes clip ids from all lists; with ripple, later clips on the affected
// tracks shift left to close the gap.
void remove(ClipLists& lists, const QStringList& clipIds, bool ripple);

// Splits every listed clip that strictly contains `at`. Right halves of
// linked clips get a new shared link id. Returns the ids of new right halves.
QStringList split(ClipLists& lists, const QStringList& clipIds, Flicks at);

// Moves clips by `delta` (clamped so nothing starts before 0) and optionally
// to other tracks (trackMap: old trackId -> new trackId). Overwrites targets.
void move(ClipLists& lists, const QStringList& clipIds, Flicks delta, const QHash<QString, QString>& trackMap = {});

// Trims one edge of a clip. `mediaDuration` 0 = unlimited (images).
// The edge is clamped by the media bounds, a minimum length and (unless
// ripple) the neighbouring clips. With ripple (end edge only), later clips on
// the track shift by the length change.
enum class Edge { Start, End };
Flicks trim(QVector<Clip>& clips, const QString& clipId, Edge edge, Flicks newEdgeTime, Flicks mediaDuration,
            Flicks minDuration, bool ripple);

// Returns `t` moved to the nearest snap point within tolerance, or `t`.
Flicks snap(Flicks t, const QVector<Flicks>& points, Flicks tolerance, bool* snapped = nullptr);

// Collects snap points: 0, playhead, every clip edge (except excluded clips).
QVector<Flicks> snapPoints(const QVector<Track>& tracks, Flicks playhead, const QStringList& excludeClipIds);

} // namespace edit

} // namespace mf
