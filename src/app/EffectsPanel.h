#pragma once
// Effects & Transitions library: browse by category, search, read what an
// item does, and apply it to the selected clip (double-click / Apply) or
// drag it onto a clip in the timeline.

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

namespace mf {

// Drag-and-drop format: "fx:<effect id>" or "tr:<transition id>".
inline constexpr const char* kEffectMimeType = "application/x-motionforge-effect";

class EffectsPanel : public QWidget {
    Q_OBJECT
public:
    explicit EffectsPanel(QWidget* parent = nullptr);
    void setApplyEnabled(bool enabled);

signals:
    // kind: "fx" or "tr"
    void applyRequested(const QString& kind, const QString& id);

private:
    void filter(const QString& text);
    void current();

    QTreeWidget* m_tree;
    QLineEdit* m_search;
    QLabel* m_description;
    QPushButton* m_apply;
};

} // namespace mf
