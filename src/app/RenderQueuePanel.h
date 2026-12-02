#pragma once
// Dock panel listing exports: progress bar, speed, time left, result.
// Buttons: Cancel, Remove, Clear Finished, Open Folder, Play.

#include <QHash>
#include <QWidget>

class QLabel;
class QProgressBar;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace mf {

class RenderQueue;

class RenderQueuePanel : public QWidget {
    Q_OBJECT
public:
    explicit RenderQueuePanel(RenderQueue* queue, QWidget* parent = nullptr);

private:
    void addRow(int id);
    void updateRow(int id);
    void removeRow(int id);
    void updateButtons();
    int selectedId() const;

    RenderQueue* m_queue;
    QTreeWidget* m_list = nullptr;
    QHash<int, QTreeWidgetItem*> m_items;
    QHash<int, QProgressBar*> m_bars;
    QLabel* m_empty = nullptr;
    QPushButton* m_cancel = nullptr;
    QPushButton* m_remove = nullptr;
    QPushButton* m_clear = nullptr;
    QPushButton* m_folder = nullptr;
    QPushButton* m_play = nullptr;
};

} // namespace mf
