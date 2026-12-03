#pragma once
// "Watch it edit": after Auto Edit has made its choices, they are shown one by
// one like a person editing: each clip is checked on screen, the choices are
// listed, then a cursor puts every clip, transition, title, the music and the
// colour look on the real timeline. Everything shown is what was really done.

#include "ClipAnalysis.h"
#include "Timeline.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <functional>

class QPushButton;

namespace mf {

class Project;

// ---- the edit, replayed step by step (pure; tested)
struct EditAction {
    enum class Kind { Music, Beats, Clip, Transition, Graphics, Title, Captions, Effect, Look };
    Kind kind = Kind::Clip;
    QString clipId;          // the clip the step is about (for the cursor)
    QString trackId;
    Flicks start = 0, end = 0;
    QString caption;         // "Transition: Dissolve"
    QVector<Track> after;    // the timeline after this step (the last one is the finished edit)
};
// maxEach: at most this many single steps per kind; the rest are done together.
QVector<EditAction> replayEdit(const QVector<Track>& finished, const Project& project, double bpm, int maxEach = 1000);

// What the clip check found, one line each, starting with "✓", "✗" or "•".
// used: the clip on the timeline (nullptr = not used); leftOut: why it was left out.
QStringList clipNotes(const ClipAnalysis& a, bool isVideo, const Clip* used, const QString& leftOut,
                      const QString& storyRole, int spokenWords = 0);

// ---- the on-screen show
struct ShowStep {
    enum class Kind { Card, Choice, Edit, Done };
    Kind kind = Kind::Edit;
    int phase = 0;                 // 0 look at clips, 1 choose, 2 edit, 3 done
    QString title;
    QStringList lines;             // card / choice lines (shown one after another)
    QImage picture;                // card picture, or what is dragged
    std::function<QPoint()> from;  // where a drag starts (host coordinates); optional
    std::function<QPoint()> to;    // where the cursor goes; optional
    std::function<void()> apply;   // the change, made at the click
    double seconds = 1.2;          // at 1x
};

class AutoEditShow : public QWidget {
    Q_OBJECT
public:
    // Covers `host` (the main window) and blocks its input while it runs.
    // cardArea: where the cards are shown (host coordinates), e.g. the monitor.
    AutoEditShow(QWidget* host, QVector<ShowStep> steps, std::function<QRect()> cardArea, double speed = 1.0);
    // Plays the steps (a local event loop). `finish` runs at the end and on
    // Skip, so the result is always the complete edit.
    void run(const std::function<void()>& finish);
    bool skipped() const { return m_skipped; }

protected:
    void paintEvent(QPaintEvent*) override;
    bool event(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;

private:
    void tick();
    void beginStep();
    void stop(bool skip);
    void placeControls();
    QPointF cursorAt(double t) const;
    void paintBanner(QPainter& p);
    void paintCard(QPainter& p, const ShowStep& s, double t);
    void paintEdit(QPainter& p, const ShowStep& s, double t);

    QPointer<QWidget> m_host;
    QVector<ShowStep> m_steps;
    std::function<QRect()> m_cardArea;
    double m_speed = 1.0;
    int m_index = -1;
    double m_t = 0;            // seconds into the current step (at 1x)
    bool m_applied = false;
    bool m_skipped = false;
    bool m_running = false;
    QPointF m_cursor{-100, -100};
    QPointF m_stepFrom, m_dragFrom, m_dragTo;
    bool m_hasDrag = false, m_hasTarget = false;
    QTimer m_timer;
    QElapsedTimer m_clock;
    QEventLoop m_loop;
    QWidget* m_controls = nullptr;
    QList<QPushButton*> m_speedButtons;
};

} // namespace mf
