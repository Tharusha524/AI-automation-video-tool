#pragma once
// "Change it": after Auto Edit, the video is changed by asking (one click),
// not by editing by hand. Each change is one undo step.

#include "AutoEditDialog.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;

namespace mf {

class ChangeItPanel : public QWidget {
    Q_OBJECT
public:
    explicit ChangeItPanel(QWidget* parent = nullptr);
    // What the last change did (or why it could not be done).
    void setResult(const QString& text);
    void setBusy(bool busy);
    // Talking videos say "the full talk" instead of scene lengths, etc.
    void setTalk(bool talk);

signals:
    void changeRequested(mf::AutoChange change);
    void promptRequested(const QString& text);
    void undoRequested();

private:
    QLabel* m_result = nullptr;
    QLineEdit* m_prompt = nullptr;
    QPushButton* m_doIt = nullptr;
    QLabel* m_lengthHint = nullptr;
    QList<QPushButton*> m_buttons;
};

} // namespace mf
