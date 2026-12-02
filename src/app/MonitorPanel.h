#pragma once

#include "Flicks.h"

#include <QImage>
#include <QPolygonF>
#include <QVector>
#include <QTransform>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QToolButton;

namespace mf {

class PlaybackEngine;

// Draws the latest program frame, scaled to fit, on a black background, plus
// on-canvas transform handles for the selected layer:
// drag inside = move · corner = scale · round handle = rotate · click = select.
class FrameView : public QWidget {
    Q_OBJECT
public:
    enum class DragMode { Move = 0, Scale, Rotate };
    struct Selection {
        bool valid = false;
        QTransform world;   // layer content -> canvas
        QRectF rect;        // visible content rectangle
        QPointF anchor;     // anchor point in canvas coordinates
    };

    // Editable points drawn on top of the frame (motion paths, path masks).
    struct EditHandle {
        enum class Kind { Key = 0, Tangent, Point };
        int id = 0;
        Kind kind = Kind::Key;
        QPointF pos;       // canvas
        QPointF lineFrom;  // canvas; a tangent is drawn as a line from here
    };
    struct EditOverlay {
        QVector<QPolygonF> paths;  // canvas polylines
        QVector<EditHandle> handles;
        bool isEmpty() const { return paths.isEmpty() && handles.isEmpty(); }
    };

    explicit FrameView(QWidget* parent = nullptr);
    void setFrame(const QImage& frame) { m_frame = frame; update(); }
    void setMessage(const QString& msg) { m_message = msg; update(); }
    void setCanvasSize(QSize s) { m_canvas = s; update(); }
    void setSelection(const Selection& s) { m_sel = s; update(); }
    void setOverlayEnabled(bool on) { m_overlay = on; update(); }
    void setEditOverlay(const EditOverlay& o) { m_edit = o; update(); }
    const EditOverlay& editOverlay() const { return m_edit; }
    // Pen tool: clicks add points instead of selecting / moving layers.
    void setPenMode(bool on);
    bool penMode() const { return m_pen; }
    // The edit handle within reach of a view position (-1 = none).
    int handleAt(QPointF viewPos) const;
    const QImage& frame() const { return m_frame; }
    QTransform canvasToView() const;

signals:
    void layerPicked(QPointF canvasPos);
    void transformDrag(int mode, QPointF startCanvas, QPointF currentCanvas, bool finished);
    // An edit handle is dragged (alt = break the tangent / pull handles out).
    void handleDragged(int id, QPointF canvasPos, bool finished, bool alt);
    // Pen tool input. phase: 0 = press, 1 = drag, 2 = release.
    void penInput(QPointF canvasPos, int phase);
    void penFinished(); // Enter / Escape


protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    QRectF frameRect() const;
    QPolygonF selectionPolygon() const;   // view coordinates
    QPointF rotateHandle() const;         // view coordinates

    QImage m_frame;
    QString m_message;
    QSize m_canvas{1920, 1080};
    Selection m_sel;
    bool m_overlay = true;
    int m_drag = -1;
    EditOverlay m_edit;
    bool m_pen = false;
    bool m_penDown = false;
    int m_dragHandle = -1;
    QPointF m_dragStart; // canvas
};

// Program monitor: timeline playback + transport controls.
class MonitorPanel : public QWidget {
    Q_OBJECT
public:
    MonitorPanel(PlaybackEngine* engine, QWidget* parent = nullptr);

    void setPreviewScale(double scale); // updates the combo box
    bool useProxies() const;
    void setTimelineEmpty(bool empty);
    FrameView* view() const { return m_view; }

signals:
    void previewScaleChanged(double scale);
    void useProxiesChanged(bool use);

private:
    void updateTime(Flicks t);
    void updateStats();

    PlaybackEngine* m_engine;
    FrameView* m_view;
    QToolButton* m_play;
    QLabel* m_time;
    QComboBox* m_quality;
    QCheckBox* m_proxies;
    QLabel* m_stats;
    bool m_empty = true;
};

} // namespace mf
