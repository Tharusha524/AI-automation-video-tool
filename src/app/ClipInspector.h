#pragma once
// Property editor for the selected timeline clip (layer): transform, opacity,
// crop, text, shape, solid colour and parent. Every edit is undoable; value
// drags merge into one undo step. The keyframe button (◆) next to each
// animatable property: grey = not animated (click to start animating),
// hollow orange = animated (click to add a key here), filled = key at the
// playhead (click to remove it). Right-click it to stop animating.

#include "Flicks.h"

#include <QJsonObject>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <functional>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QPlainTextEdit;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace mf {

class Project;
struct Clip;

class PropertyRow : public QWidget {
    Q_OBJECT
public:
    PropertyRow(const QString& property, double min, double max, double step, const QString& suffix,
                QWidget* parent = nullptr);
    QString property() const { return m_property; }
    void setState(double value, bool animated, bool keyHere);
    QDoubleSpinBox* spin() const { return m_spin; }
    // Static-only properties (e.g. fade lengths) hide the keyframe button.
    void setKeyframeable(bool on);

signals:
    void edited(const QString& property, double value);
    void keyClicked(const QString& property);
    void stopAnimating(const QString& property);

private:
    QString m_property;
    QToolButton* m_key;
    QDoubleSpinBox* m_spin;
    int m_keyState = -1; // last drawn (animated, keyHere): restyling is expensive
};

class ClipInspector : public QWidget {
    Q_OBJECT
public:
    explicit ClipInspector(QWidget* parent = nullptr);

    void setClip(Project* project, const QString& clipId);
    QString clipId() const { return m_clipId; }
    void setTime(Flicks t);   // playhead (timeline time)

signals:
    // Audio clips: "Normalize Loudness" pressed (MainWindow measures it).
    void normalizeRequested(const QString& clipId);
    // "Draw with Pen" pressed: MainWindow starts the pen tool on the monitor.
    void penMaskRequested(const QString& clipId);

protected:
    bool eventFilter(QObject* obj, QEvent* e) override;

private:
    void rebuild();
    void refresh();
    const Clip* clip() const;
    PropertyRow* addRow(QFormLayout* form, const QString& property, double min, double max, double step,
                        const QString& suffix, const QString& label = {});
    void editContent(const QString& field, const std::function<void(QJsonObject&)>& change, bool merge = true);
    QToolButton* colourButton(const QString& field);
    void buildTextSection();
    void buildShapeSection();
    void buildSolidSection();
    void buildAnimationBox(const QString& field, const QString& title);
    // Phase 5 sections (ClipInspectorFx.cpp)
    void buildTimeSection();
    void buildCompositingSection(bool adjustment);
    void buildTransitionsSection();
    void buildMasksSection();
    void buildEffectsSection();
    void buildCameraSection();
    void buildAudioSection();
    void buildParticlesSection();
    void buildTextStyleBox();
    // Motion preset picker (layer presets, or camera moves for Camera layers).
    QWidget* motionRow(QWidget* parent, bool camera);
    static QString structureSignature(const Clip& c);

    QPointer<Project> m_project;
    QString m_clipId;
    int m_builtKind = -1;
    QString m_builtSignature; // rebuild when effects/masks/3D change
    Flicks m_time = 0;
    QVBoxLayout* m_layout = nullptr;
    QScrollArea* m_scroll = nullptr;
    QWidget* m_body = nullptr;
    QLabel* m_title = nullptr;
    QVector<PropertyRow*> m_rows;
    QVector<std::function<void()>> m_refreshers; // update non-property widgets
    QTimer m_textTimer;
    QPlainTextEdit* m_textEdit = nullptr;
    bool m_refreshing = false;
};

} // namespace mf
