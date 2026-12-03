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
    bool speech = true;      // keep what people say: their voice, no cuts inside words (Whisper)
    bool captions = true;    // captions from the speech
    // Talking videos (one person speaking): 0 automatic, 1 short (~30 s),
    // 2 medium (~60 s), 3 full (everything except filler and repeats).
    int length = 0;
};

class AutoEditDialog : public QDialog {
    Q_OBJECT
public:
    explicit AutoEditDialog(QWidget* parent = nullptr);
    AutoEditRequest request() const;
    void addFiles(const QStringList& files);
    void setShowEditing(bool on);
    // Speech options need the Whisper model; `why` explains when they don't.
    void setSpeechAvailable(bool available, const QString& why);

protected:
    void dragEnterEvent(class QDragEnterEvent* e) override;
    void dropEvent(class QDropEvent* e) override;

private:
    void update();
    QListWidget* m_list = nullptr;
    QLineEdit* m_music = nullptr;
    QLineEdit* m_title = nullptr;
    QComboBox* m_format = nullptr;
    QComboBox* m_length = nullptr;
    QCheckBox* m_show = nullptr;
    QCheckBox* m_speech = nullptr;
    QCheckBox* m_captions = nullptr;
    QPushButton* m_go = nullptr;
};

} // namespace mf
