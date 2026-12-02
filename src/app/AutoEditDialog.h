#pragma once
// Auto Edit: give the clips (and music), one click, a finished video.

#include <QDialog>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace mf {

struct AutoEditRequest {
    QStringList files;   // videos and photos, in any order
    QString music;       // optional
    QString title;       // optional (never invented)
    int format = 0;      // 0 automatic, 1 landscape 16:9, 2 vertical 9:16
    bool showEditing = true; // show the editing step by step
};

class AutoEditDialog : public QDialog {
    Q_OBJECT
public:
    explicit AutoEditDialog(QWidget* parent = nullptr);
    AutoEditRequest request() const;
    void addFiles(const QStringList& files);
    void setShowEditing(bool on);

protected:
    void dragEnterEvent(class QDragEnterEvent* e) override;
    void dropEvent(class QDropEvent* e) override;

private:
    void update();
    QListWidget* m_list = nullptr;
    QLineEdit* m_music = nullptr;
    QLineEdit* m_title = nullptr;
    QComboBox* m_format = nullptr;
    QCheckBox* m_show = nullptr;
    QPushButton* m_go = nullptr;
};

} // namespace mf
