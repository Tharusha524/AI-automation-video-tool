#pragma once
// Custom-drawn timeline editor.
//
// Mouse: click ruler = move playhead (drag to scrub) · click clip = select
// (Ctrl = add/remove) · drag clip = move (also to another track) · drag clip
// edge = trim (hold Ctrl = ripple trim) · wheel = scroll · Ctrl+wheel = zoom
// · drop media from the library = add to the timeline.
// Edits go through timeline_ops, so they are all undoable.

#include "BeatDetector.h"
#include "Flicks.h"
#include "Timeline.h"

#include <QPointer>
#include <QSet>
#include <QWidget>

#include <functional>

namespace mf {

class Project;
class ThumbnailCache;
class WaveformCache;

class TimelineWidget : public QWidget {
    Q_OBJECT
public:
    TimelineWidget(ThumbnailCache* thumbs, WaveformCache* waves, QWidget* parent = nullptr);

    void setProject(Project* project);
    void setPlayhead(Flicks t);
    Flicks playhead() const { return m_playhead; }

    QStringList selectedClips() const { return QStringList(m_selection.begin(), m_selection.end()); }
    void selectClips(const QStringList& ids);
    void clearSelection();

    bool snapping() const { return m_snap; }
    void setSnapping(bool on);

    // Beat analysis of a media item (null if none). Music clips on audio
    // tracks then show beat markers (downbeats brighter) and their beats
    // become snap points.
    using BeatLookup = std::function<const BeatInfo*(const MediaItem&)>;
    void setBeatLookup(BeatLookup lookup);
    // Beat times on the timeline from the music clips (sorted).
    QVector<Flicks> beatSnapPoints(const QStringList& excludeClipIds = {}) const;

    // Zoom (pixels per second) and horizontal scroll position.
    double pixelsPerSecond() const { return m_pps; }
    void setPixelsPerSecond(double pps, int anchorX = -1);
    void zoomIn() { setPixelsPerSecond(m_pps * 1.5); }
    void zoomOut() { setPixelsPerSecond(m_pps / 1.5); }
    void zoomToFit();
    Flicks scrollTime() const { return m_scroll; }
    void setScrollTime(Flicks t);
    Flicks contentDuration() const; // timeline length + margin
    Flicks visibleDuration() const;

    // Where [start, end) on a track is drawn (widget coordinates); empty if
    // the track is not shown.
    QRect areaFor(const QString& trackId, Flicks start, Flicks end) const;

    static constexpr int kHeaderWidth = 150;
    static constexpr int kRulerHeight = 28;

signals:
    void seekRequested(qint64 time);
    void selectionChanged();
    void viewChanged(); // zoom or scroll changed
    // An effect ("fx") or transition ("tr") was dropped on a clip.
    // nearEnd: dropped on the right half of the clip (transitions -> Out).
    void effectDropped(const QString& clipId, const QString& kind, const QString& id, bool nearEnd);
    // "Track Sound…" chosen on an audio track's header.
    void trackSoundRequested(const QString& trackId);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragMoveEvent(QDragMoveEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;
    void dropEvent(QDropEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    struct Row {
        QString trackId;
        TrackType type;
        int y;
        int h;
    };
    struct Hit {
        QString clipId;
        QString trackId;
        enum Zone { None, Body, StartEdge, EndEdge, FadeIn, FadeOut } zone = None;
    };
    enum class Drag { None, Scrub, Move, TrimStart, TrimEnd, FadeIn, FadeOut };

    void rebuildRows();
    const Row* rowAt(int y) const;
    const Row* rowFor(const QString& trackId) const;
    Hit hitTest(const QPoint& p) const;
    int xFor(Flicks t) const;
    Flicks timeAt(int x) const;
    Flicks frameRound(Flicks t) const;
    Flicks snapTolerance() const;
    Flicks snapped(Flicks t, const QStringList& exclude, bool* didSnap = nullptr) const;
    QRect clipRect(const Row& row, const Clip& c, Flicks offset = 0) const;

    void paintRuler(QPainter& p);
    void paintHeaders(QPainter& p);
    void paintClip(QPainter& p, const Row& row, const Clip& c, bool ghost, Flicks offset = 0);
    void finishMove();
    void finishTrim();
    void toggleTrackState(const QString& trackId, int which);
    void addTrack(TrackType type);
    void deleteTrack(const QString& trackId);

    QPointer<Project> m_project;
    ThumbnailCache* m_thumbs;
    WaveformCache* m_waves;
    QVector<Row> m_rows;
    QSet<QString> m_selection;
    Flicks m_playhead = 0;
    Flicks m_scroll = 0;
    double m_pps = 60.0;
    bool m_snap = true;
    BeatLookup m_beatLookup;

    // Drag state
    Drag m_drag = Drag::None;
    QPoint m_pressPos;
    QString m_dragClip;
    QString m_dragTrack;
    Flicks m_dragOffset = 0;   // move: time delta; trim: new edge time
    int m_dragRowDelta = 0;
    bool m_dragActive = false;
    Flicks m_snapLine = -1;    // drawn while snapping
    Flicks m_dropTime = -1;    // library drop preview
    QString m_dropTrack;
};

} // namespace mf
