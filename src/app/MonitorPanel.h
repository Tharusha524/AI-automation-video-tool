#pragma once

#include "Flicks.h"

#include <QImage>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QToolButton;

namespace mf {

class PlaybackEngine;

// Draws the latest program frame, scaled to fit, on a black background.
class FrameView : public QWidget {
    Q_OBJECT
public:
    explicit FrameView(QWidget* parent = nullptr);
    void setFrame(const QImage& frame) { m_frame = frame; update(); }
    void setMessage(const QString& msg) { m_message = msg; update(); }
    const QImage& frame() const { return m_frame; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QImage m_frame;
    QString m_message;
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
