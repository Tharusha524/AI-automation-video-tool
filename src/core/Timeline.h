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
    double speed = 1.0;  // playback rate (0.1 .. 10); 2 = twice as fast
    bool reversed = false;
    QJsonObject look;    // blend mode, effects, masks, matte, transitions, 3D, motion blur

    Flicks end() const { return start + duration; }
    bool contains(Flicks t) const { return t >= start && t < end(); }
    // Source time shown at timeline time t. sourceIn is the source time at
    // the clip's first frame; forward clips count up from it, reversed clips
    // count down. Keyframes use the same time base, so they stay attached to
    // the content when the clip is moved, trimmed or split.
    Flicks sourceTime(Flicks t) const
    {
        if (hasSpeedRamp())
            return rampSourceTime(t);
        const Flicks d = Flicks(double(t - start) * speed);
        return reversed ? sourceIn - d : sourceIn + d;
    }
    // Speed ramp (time remap curve) instead of a constant speed.
    bool hasSpeedRamp() const
    {
        const auto it = props.constFind(prop::TimeRemap);
        return it != props.constEnd() && it->keys.size() >= 2;
    }
    Flicks rampSourceTime(Flicks t) const;
    // Speed (source seconds per timeline second) at timeline time t.
    double speedAt(Flicks t) const;
    // Source time of the media frame to show at t. A reversed clip covers
    // the source range that *ends* at sourceIn, so it shows the frame just
    // before the mapped time (otherwise it would be one frame late).
    Flicks mediaTime(Flicks t) const
    {
        return reversed && !hasSpeedRamp() ? sourceTime(t) - 1 : sourceTime(t);
    }
    // Amount of source material covered by the clip.
    Flicks sourceSpan() const { return hasSpeedRamp() ? rampSourceSpan() : Flicks(double(duration) * speed); }
    Flicks rampSourceSpan() const;
    // Inverse of sourceTime(): timeline time at which source time st is shown.
    Flicks timelineTime(Flicks st) const
    {
        if (hasSpeedRamp())
            return rampTimelineTime(st);
        const double d = double(reversed ? sourceIn - st : st - sourceIn) / (speed > 0 ? speed : 1.0);
        return start + Flicks(d);
    }
    Flicks rampTimelineTime(Flicks st) const;
    // Keeps a speed ramp attached to the content when the clip's start moves
    // by `delta` (splits, trims): its keys are relative to the clip start.
    void shiftRampKeys(Flicks delta);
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
    // Audio tracks: the whole track's sound (after its clips are mixed).
    double volumeDb = 0;  // -60 .. +12
    double pan = 0;       // -100 (left) .. 100 (right)
    double eqLow = 0, eqMid = 0, eqHigh = 0; // dB (as the clip EQ)
    bool hasMix() const { return volumeDb != 0 || pan != 0 || eqLow != 0 || eqMid != 0 || eqHigh != 0; }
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

// Changes a clip's speed keeping its start and content (the duration
// changes); limited by the next clip (content beyond it is trimmed).
void setSpeed(QVector<Clip>& clips, const QString& clipId, double speed, Flicks frame);
// Reverses a clip in place (same timeline range, content played backwards).
void setReversed(QVector<Clip>& clips, const QString& clipId, bool reversed);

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
