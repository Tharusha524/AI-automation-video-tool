#pragma once
// Curve editor for one animated property of the selected clip.
//
// Shows value over time with keyframes as diamonds. Drag a keyframe to change
// its time and value (hold Shift to change only the value). Select a keyframe
// to see the Bezier handles of the segment leaving it and drag them to shape
// the easing, or pick a preset (Linear, Ease In/Out, Back, Hold).

#include "Animation.h"

#include <QPointer>
#include <QWidget>

class QComboBox;
class QLabel;

namespace mf {

class Project;
struct Clip;

class CurveView : public QWidget {
    Q_OBJECT
public:
    explicit CurveView(QWidget* parent = nullptr);
    void setTarget(Project* project, const QString& clipId, const QString& property);
    void setPlayhead(Flicks timelineTime);
    int selectedKey() const { return m_selected; }
    void selectKey(int index);

signals:
    void selectedKeyChanged(int index);
    void seekRequested(qint64 timelineTime);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    const Clip* clip() const;
    const Property* property() const;
    void computeRange();
    QPointF toScreen(Flicks sourceTime, double value) const;
    Flicks timeAt(double x) const;
    double valueAt(double y) const;
    QRectF plotRect() const;

    QPointer<Project> m_project;
    QString m_clipId;
    QString m_property;
    Flicks m_playhead = 0;
    Flicks m_t0 = 0, m_t1 = 1;
    double m_v0 = 0, m_v1 = 1;
    int m_selected = -1;
    enum class Drag { None, Key, Handle1, Handle2, Playhead } m_drag = Drag::None;
    bool m_rangeFrozen = false;
};

class KeyframeEditor : public QWidget {
    Q_OBJECT
public:
    explicit KeyframeEditor(QWidget* parent = nullptr);
    void setClip(Project* project, const QString& clipId);
    void setPlayhead(Flicks t);
    CurveView* curve() const { return m_curve; }

signals:
    void seekRequested(qint64 timelineTime);

private:
    void refreshProperties();
    void applyEasing(const Easing& e);

    QPointer<Project> m_project;
    QString m_clipId;
    QComboBox* m_property;
    CurveView* m_curve;
    QLabel* m_info;
    QWidget* m_presets;
};

} // namespace mf
