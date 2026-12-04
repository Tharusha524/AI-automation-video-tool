#pragma once
// Auto Edit: give the clips (and music), one click, a finished video.

#include <QDialog>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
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
    // Optional: how to edit it, in the user's words ("30 seconds, vertical,
    // yellow captions, blur the background"). Followed from the first edit;
    // whatever it does not say, Auto Edit chooses.
    QString instructions;

    // Set by "Change it" (the dialog leaves them alone).
    QString style;             // "" automatic, "talk", or a style (template) id
    double targetSeconds = 0;  // talking videos: wanted length (0 = from `length`)
    double sceneSeconds = 0;   // other videos: scene length (0 = the style's)
    double captionScale = 1.0; // caption size (1 = normal)
    double captionLift = 0;    // caption position: up by this share of the height
    bool captionsHidden = false;
    double musicDb = 0;        // music track level
    quint32 captionColour = 0; // 0 = white
    QStringList dropParts;     // talking videos: parts the user asked to leave out
    QString startWith;         // talking videos: the part to start with

    // The look ("Change it" step 3). People-based parts (text behind,
    // a new background) need the people model.
    QString behindText;        // big text behind the people ("" = none)
    double behindSeconds = 0;  // how long (0 = the whole video)
    int background = 0;        // 0 original, 1 blurred, 2 a colour, 3 a picture / video
    quint32 backgroundColour = 0;
    QString backgroundFile;
    QString logoFile;          // "" = none
    int logoCorner = 1;        // 0 top left, 1 top right, 2 bottom left, 3 bottom right
    QString particles;         // particle preset id ("" = none)
    QStringList effects;       // "bw", "vintage", "warm", "cool", "glow", "vignette", "grain", "bright"
    QString motion;            // "zoom" (slow zoom in), "shake", "" = none
};

// "Change it": what can be changed in a finished Auto Edit with one click.
enum class AutoChange {
    Shorter, Longer, OtherStyle,
    CaptionsBigger, CaptionsSmaller, CaptionsHigher, CaptionsLower, CaptionsOnOff,
    MusicQuieter, MusicLouder, MusicOff, MusicChange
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
    QPlainTextEdit* m_instructions = nullptr;
    QComboBox* m_format = nullptr;
    QComboBox* m_length = nullptr;
    QCheckBox* m_show = nullptr;
    QCheckBox* m_speech = nullptr;
    QCheckBox* m_captions = nullptr;
    QPushButton* m_go = nullptr;
};

} // namespace mf
