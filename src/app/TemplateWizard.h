#pragma once
// "Create Video from Template" dialog.
//
// Left: the template gallery (built-in + user templates) with descriptions.
// Right: a form built automatically from the chosen template's input slots
// (texts, text lists, colours, single images / media / music, ordered media
// lists), plus options: destination (current project or a new one), canvas,
// beat sync, scene length and colour look.
//
// The dialog only collects a TemplateRequest; MainWindow imports the files,
// analyses the music and builds the timeline (see MainWindow::createFromTemplate).

#include "Flicks.h"
#include "MediaItem.h"
#include "TemplateEngine.h"
#include "SpeechCuts.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QHash>
#include <QSize>
#include <QVariant>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QWidget;

namespace mf {

class Project;
class ThumbnailCache;

// Everything needed to generate a video. Media are referenced by file path:
// files already in the project are reused, the rest are imported.
struct TemplateRequest {
    TemplateDef tpl;
    QHash<QString, QString> texts;
    QHash<QString, quint32> colours;
    QHash<QString, QString> files;          // Image / Media / Audio slots
    QHash<QString, QStringList> fileLists;  // MediaList slots
    bool beatSync = true;
    bool bestMoments = true;                // use the best part of each video
    bool smartOrder = false;                // best first, similar together, skip duplicates / bad clips
    QString lookFor;                        // "a person smiling, people celebrating" (CLIP); empty = quality only
    bool storyOrder = false;                // opening, people, action, reactions, details, ending (CLIP)
    bool preferPeople = false;              // moments / clips with (smiling) faces first (face model)
    bool brainStory = false;                // the editing brain plans the story (order, key clips, left out)
    QString storyTitle;                     // for the brain: what the video is called
    bool askStory = true;                   // show the story order before making the video (interactive)
    bool autoMode = false;                  // Auto Edit: no notes window, no auto-play (the caller shows the result)
    QHash<QString, SpeechWords> speech;     // file -> spoken words (never cut inside a word)
    QStringList keepSound;                  // files whose own sound is kept
    double sceneSeconds = 0;                // 0 = template default
    QString look;                           // "" = template default
    bool newProject = true;
    QString projectName;
    QSize canvas{1920, 1080};
    Rational fps{30, 1};
};

// Media types a slot accepts (for file dialogs and the library picker).
bool slotAccepts(TemplateSlot::Type type, const MediaItem& item);
bool slotAcceptsFile(TemplateSlot::Type type, const QString& path);

class TemplateWizard : public QDialog {
    Q_OBJECT
public:
    // `project` (may be null) is the open project: its media can be picked and
    // it can be the destination.
    TemplateWizard(const QVector<TemplateDef>& templates, const Project* project, ThumbnailCache* thumbs,
                   QWidget* parent = nullptr);

    ~TemplateWizard() override;

    TemplateRequest request() const;
    // Waits for the gallery thumbnails; returns how many were rendered. For tests.
    int waitForThumbnails(int timeoutMs);

    // For tests / scripting.
    bool selectTemplate(const QString& id);
    void setText(const QString& slotId, const QString& text);
    void setFiles(const QString& slotId, const QStringList& paths);
    QString missingInputs() const; // empty when the request is complete

private:
    void onTemplateChanged();
    void buildForm();
    void validate();
    QStringList pickFiles(TemplateSlot::Type type, bool multiple);
    QStringList pickFromLibrary(TemplateSlot::Type type, bool multiple);
    QWidget* makeFileRow(const TemplateSlot& s);
    QWidget* makeListEditor(const TemplateSlot& s);
    QWidget* makeColourButton(const TemplateSlot& s);
    const TemplateDef* current() const;
    bool hasRepeatSection() const;

    QVector<TemplateDef> m_templates;
    const Project* m_project;
    ThumbnailCache* m_thumbs;

    QListWidget* m_list = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_description = nullptr;
    QWidget* m_formHost = nullptr;
    QFormLayout* m_form = nullptr;
    QComboBox* m_destination = nullptr;
    QLineEdit* m_name = nullptr;
    QComboBox* m_canvas = nullptr;
    QCheckBox* m_beatSync = nullptr;
    QCheckBox* m_bestMoments = nullptr;
    QCheckBox* m_smartOrder = nullptr;
    QComboBox* m_lookFor = nullptr;
    QCheckBox* m_story = nullptr;
    QCheckBox* m_people = nullptr;
    QDoubleSpinBox* m_sceneLength = nullptr;
    QComboBox* m_look = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_create = nullptr;

    // Values by slot id; kept when switching templates so shared inputs
    // (logo, music...) carry over.
    QHash<QString, QVariant> m_values;
    QHash<QString, std::function<void()>> m_refreshers; // slot id -> update its widget from m_values
    // Gallery thumbnails rendered in the background with sample media.
    void startThumbnails();
    QFutureWatcher<QVector<QImage>> m_thumbWatcher;
    std::shared_ptr<std::atomic<bool>> m_thumbCancel;
    int m_thumbsDone = 0;
};

} // namespace mf
