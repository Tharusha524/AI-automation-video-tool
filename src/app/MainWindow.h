#pragma once

#include "AutoEditDialog.h"

#include <QPointer>
#include "ClipAnalysis.h"
#include "PathEditing.h"
#include "SmartClips.h"
#include "TranslationPipeline.h"
#include "Brain.h"
#include "PortraitAnimator.h"
#include "EditWishes.h"
#include "TalkEdit.h"
#include "TemplateBuilder.h"

#include "BeatDetector.h"
#include "LayerContent.h"
#include "Project.h"
#include "SessionGuard.h"

#include <QFuture>
#include <QMainWindow>
#include <QTimer>
#include <QTransform>

#include <atomic>
#include <functional>
#include <memory>

class QAction;
class QDockWidget;
class QLabel;
class QMenu;
class QProgressBar;
class QStackedWidget;
class QTabWidget;
class QToolButton;

namespace mf {

class AppSettings;
class AutosaveManager;
class HomePage;
class InspectorPanel;
class ClipInspector;
class EffectsPanel;
class KeyframeEditor;
class MonitorPanel;
class PlaybackEngine;
class ProxyManager;
class TimelinePanel;
class WaveformCache;
class MediaImporter;
class MediaLibraryPanel;
class ThumbnailCache;
class ViewerPanel;
struct ImportBatchResult;
struct TemplateRequest;
class AiService;
struct ExportSettings;
class RenderQueue;
class RenderQueuePanel;

// Uses the dark window frame on Windows 10/11 so the title bar matches the theme.
void enableDarkTitleBar(QWidget* window);

// True if a QMainWindow::saveState() blob contains a dock with this object
// name (layouts saved by older versions lack newer panels).
bool layoutHasDock(const QByteArray& state, const QString& objectName);

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(AppSettings& settings, QWidget* parent = nullptr);
    ~MainWindow() override;

    // When false, no modal dialogs are shown (used by automated tests):
    // questions take their safe default and errors go to the log.
    void setInteractive(bool interactive) { m_interactive = interactive; }

    // --- project lifecycle (also used by tests) ---------------------------
    bool newProject(const ProjectSettings& settings, const QString& filePath);
    bool openProject(const QString& path);
    bool recoverSession(const SessionInfo& session);
    bool saveProject();
    bool saveProjectAs(const QString& path);
    bool closeProject(); // false if the user cancelled
    void importFiles(const QStringList& paths);
    int relinkFromFolder(const QString& folder); // returns number relinked

    Project* project() const { return m_project.get(); }
    MediaImporter* importer() const { return m_importer; }
    AutosaveManager* autosave() const { return m_autosave; }
    ThumbnailCache* thumbnails() const { return m_thumbs; }
    PlaybackEngine* engine() const { return m_engine; }
    TimelinePanel* timelinePanel() const { return m_timelinePanel; }
    MonitorPanel* monitor() const { return m_monitor; }
    ProxyManager* proxies() const { return m_proxies; }
    void appendToTimeline(const QStringList& mediaIds);
    void splitAtPlayhead();
    void rebuildRenderContext();
    void addLayer(ClipKind kind, const QJsonObject& content);
    void applyEffectTo(const QString& clipId, const QString& kind, const QString& id, bool nearEnd);
    ClipInspector* clipInspector() const { return m_clipInspector; }
    MediaLibraryPanel* library() const { return m_library; }
    SessionGuard& session() { return m_session; }

    // --- automatic video generation (Phase 6) ------------------------------
    // Imports the request's files (reusing library items), analyses the music,
    // generates the video and puts it on the timeline (one undo step). Creates
    // a new project when asked to (or when none is open).
    bool createFromTemplate(const TemplateRequest& request);
    // Auto Edit: clips (+ music) in, a finished video out. Chooses the style
    // from the clips, then makes it like the template wizard with every smart
    // option on. Returns false if nothing could be made (or cancelled).
    bool autoEdit(const AutoEditRequest& request);
    QString lastAutoEditStyle() const { return m_lastAutoStyle; }
    // "Change it": changes the last Auto Edit with one click (one undo step).
    // `file`: the new music for MusicChange. Returns what was done (or why not).
    QString changeAutoEdit(AutoChange change, const QString& file = {});
    bool hasAutoEdit() const;
    // "Tell me what to change": typed wishes, done one after another as one
    // undo step. `pickMusic` chooses a song when asked for new music (may be
    // empty). Returns what was understood and done, one line each.
    // ask(kind) is called when a wish needs something from the user: "music",
    // "background", "logo" (a file) or "text" (the words); "" = not given.
    QString applyWishes(const QString& prompt, const std::function<QString(const QString& kind)>& ask = {});
    // What the instructions of the last new Auto Edit asked for and what was
    // done, one line each ("" without instructions).
    QString lastInstructionsAnswer() const { return m_instructionsAnswer; }
    class ChangeItPanel* changePanel() const { return m_changePanel; }
    // Auto Edit speech: what is said in each video (Whisper word timings,
    // cached per file); empty for clips without speech.
    QHash<QString, SpeechWords> listenToClips(const QStringList& mediaIds, bool* cancelled);
    // Captions from the kept speech of the clips on the timeline (one track).
    int addSpeechCaptions(const QHash<QString, SpeechWords>& speech);
    // Tests: play the Auto Edit show even when not interactive, at this speed.
    void setAutoEditShowForTests(double speed) { m_autoShowSpeed = speed; m_forceAutoShow = true; }
    int lastAutoEditShowSteps() const { return m_lastShowSteps; }
    // Saves the timeline as a user template (<data>/Templates); returns the file path.
    QString saveTimelineAsTemplate(const TemplateBuildSpec& spec);
    void onCreateFromTemplate();
    void onAutoEdit();
    void onLogoRevealStudio();
    void onSaveAsTemplate();
    // Analyses every music clip on the timeline that has no beat data yet.
    int detectBeatsInTimeline();
    const BeatInfo* beatsFor(const MediaItem& m);
    // Beat grid corrections on the music clip under the playhead (or the
    // selected audio clip). Saved for that music file; false if there is no
    // music clip with beats there.
    enum class BeatEdit { BeatsPerBar, BarStartHere, MoveBeatHere, AddBeat, RemoveBeat, DetectAgain };
    bool editBeatGrid(BeatEdit edit, int value = 0);

    // --- audio studio (Phase 8) ---------------------------------------------
    // Audio-track clips among `clipIds` (a selected video clip brings its
    // linked audio).
    QStringList audioClipsOf(const QStringList& clipIds) const;
    // Sets each clip's volume so it measures `targetLufs` (one undo step).
    // Returns the number of clips changed.
    int normalizeLoudness(const QStringList& clipIds, double targetLufs = -14.0);
    // Lowers the given music clips by duckDb wherever the other audio clips
    // contain speech (volume keyframes, one undo step). Returns the number of
    // speech passages found.
    int duckMusicUnderVoice(const QStringList& musicClipIds, double duckDb = 12.0);

    // --- tools & optional AI (Phase 8) ---------------------------------------
    AiService& ai();
    // Cuts the selected video clips where the shot changes (classic analysis,
    // no AI). Returns the number of cuts.
    int splitAtSceneChanges(const QStringList& clipIds);
    // Speech to text with a Whisper model: one text layer per line on a new
    // "Subtitles" track (one undo step). clipIds empty = the whole timeline
    // mix. Returns the number of lines, or -1 on error (message shown/logged).
    int generateSubtitles(const QString& modelPath, const QString& language, const QStringList& clipIds);
    // Translates every subtitle line onto a new subtitle track (one undo step).
    // Returns the number of lines, -1 on error / cancel.
    int translateSubtitles(const QString& modelDir, const QString& from, const QString& to, bool hideOriginal);
    // <data>/Translation/<name> (glossary.json, memory.json).
    QString translationFile(const QString& name) const;
    // Lines the user corrected after a translation go into the memory.
    int learnTranslationCorrections(TranslationMemory& memory);
    // Reads `text` with a voice and puts it on a new audio track at `at`
    // (optionally with subtitles). Returns the new audio clip id ("" on error).
    QString addVoiceOver(const QString& voiceDir, const QString& text, double speed, Flicks at, bool subtitles);
    // Best-moment analysis (and the CLIP description when withAi and the model
    // is set up) of media items, cached on disk. Empty if cancelled.
    // frameDescriptions: also describe one frame per second (for "look for").
    QHash<QString, ClipAnalysis> analyseClips(const QStringList& mediaIds, bool withAi, bool* cancelled = nullptr,
                                              bool frameDescriptions = false);
    // "Look for" (CLIP): fills each analysis' relevance for the wish
    // ("a person smiling, people celebrating"). False if CLIP isn't available.
    bool applyLookFor(QHash<QString, ClipAnalysis>& analyses, const QString& lookFor);
    // Story roles of the clips (CLIP; empty scores without it) and the plan.
    StoryPlan planClipStory(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses, const QString& category);
    // Removes the background of a video clip in the background (status bar
    // shows progress, Cancel stops it). When done the clip uses the cut-out
    // (transparent) video. Returns false if it can't start.
    // people: modelPath is the fast people model (PP-HumanSeg), else U²-Net.
    bool removeVideoBackground(const QString& clipId, const QString& modelPath, bool people = false);
    bool videoMatteRunning() const { return m_matte != nullptr; }
    // "Animate this picture" (LivePortrait + YuNet): a photo in the Media
    // Library becomes a short video of the face moving; a background job
    // (same slot and Cancel as background removal). The video is added to
    // the Media Library when ready.
    bool animatePicture(const QString& mediaId, const PortraitOptions& options);
    void onAnimatePicture(const QString& mediaId);
    void cancelVideoMatte();
    // Tests: waits for the job (processing events). Returns false on timeout.
    bool waitForVideoMatte(int timeoutMs);
    bool exportSubtitles(const QString& srtPath);
    int importSubtitles(const QString& srtPath);
    // Cut-outs (transparent PNG) of library images, imported as new media.
    int removeBackgrounds(const QStringList& mediaIds, const QString& modelPath);

    // --- export (Phase 7) ----------------------------------------------------
    RenderQueue* renderQueue() const { return m_renderQueue; }
    // Snapshots the current timeline and queues an export; returns the job id.
    int queueExport(const ExportSettings& settings, const QString& name);
    void onExport();

public slots:
    void checkCrashRecovery();

protected:
    void closeEvent(QCloseEvent* e) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    void createActions();
    void createMenus();
    void createDocks();
    void createStatusBar();

    void setProject(std::unique_ptr<Project> project);
    void showHome();
    void showWorkspace();
    void applyDefaultLayout();
    void ensureDocks(const QByteArray& restoredState);
    void updateTitle();
    void updateActions();
    void rebuildRecentMenu();
    void rebuildWorkspaceMenu();
    void updateSession();

    void onNewProject();
    void onOpenProject();
    void onSaveAs();
    void onImport();
    void onImportFinished(const ImportBatchResult& result);
    void onCurrentMediaChanged(const QString& id);
    void onTimelineSelectionChanged();
    void updateGizmo();
    void onLayerPicked(QPointF canvasPos);
    void onTransformDrag(int mode, QPointF start, QPointF current, bool finished);
    void onHandleDragged(int id, QPointF canvasPos, bool finished, bool alt);
    void startPenMask(const QString& clipId);
    void finishPenMask();
    void onRemoveMedia(const QStringList& ids);
    void onRelinkMedia(const QString& id);
    void onFindMissing();
    void onRevealMedia(const QString& id);
    void onSettings();
    void onAbout();
    void onLicenses();
    void showDocument(const QString& title, const QString& resource); // Markdown from the resources
    void onSaveWorkspaceAs();
    void applySettings();

    bool maybeSave();
    // Runs `work` on a worker thread while the UI stays responsive (progress
    // dialog with Cancel when interactive). Returns false if cancelled.
    bool runBusy(const QString& label, int total,
                 const std::function<void(std::atomic<int>& done, const std::atomic<bool>& cancel)>& work);
    void info(const QString& title, const QString& text);
    void warn(const QString& title, const QString& text);

    AppSettings& m_settings;
    bool m_interactive = true;
    std::unique_ptr<Project> m_project;
    SessionGuard m_session;
    ThumbnailCache* m_thumbs = nullptr;
    MediaImporter* m_importer = nullptr;
    AutosaveManager* m_autosave = nullptr;
    WaveformCache* m_waves = nullptr;
    ProxyManager* m_proxies = nullptr;
    PlaybackEngine* m_engine = nullptr;
    RenderQueue* m_renderQueue = nullptr;
    RenderQueuePanel* m_queuePanel = nullptr;
    QDockWidget* m_queueDock = nullptr;
    QDockWidget* m_changeDock = nullptr;
    class ChangeItPanel* m_changePanel = nullptr;
    QLabel* m_renderLabel = nullptr;
    void onExportFinished(int id);
    void cleanupInterruptedExports();
    void updateRenderStatus();
    std::unique_ptr<BeatCache> m_beatCache;
    QHash<QString, BeatInfo> m_beats; // media id -> analysis (invalid = none cached)
    QTimer m_contextTimer;

    QStackedWidget* m_central = nullptr;
    HomePage* m_home = nullptr;
    ViewerPanel* m_viewer = nullptr;
    QTabWidget* m_monitorTabs = nullptr;
    MonitorPanel* m_monitor = nullptr;
    TimelinePanel* m_timelinePanel = nullptr;
    QDockWidget* m_timelineDock = nullptr;
    QMenu* m_timelineMenu = nullptr;
    MediaLibraryPanel* m_library = nullptr;
    InspectorPanel* m_inspector = nullptr;
    ClipInspector* m_clipInspector = nullptr;
    QStackedWidget* m_inspectorStack = nullptr;
    KeyframeEditor* m_keyframes = nullptr;
    QDockWidget* m_animDock = nullptr;
    EffectsPanel* m_effectsPanel = nullptr;
    QDockWidget* m_effectsDock = nullptr;
    struct GizmoDrag {
        QString clipId;
        double posX = 0, posY = 0, scaleX = 100, scaleY = 100, rotation = 0;
        QPointF anchor;
        QTransform parentInv;
        double lastAngle = 1e9; // unset
        double turned = 0;      // accumulated rotation (degrees)
        bool finished = true;
    } m_gizmo;
    path_edit::PenState m_pen;
    int m_pathDrag = -1;      // handle being dragged
    int m_pathDragSerial = 0; // one undo step per drag
    QDockWidget* m_libraryDock = nullptr;
    QDockWidget* m_inspectorDock = nullptr;
    QByteArray m_workspaceLayout; // remembered while the home page is shown
    bool m_workspaceVisible = false;

    QProgressBar* m_progress = nullptr;
    QToolButton* m_cancelImport = nullptr;
    QLabel* m_autosaveLabel = nullptr;

    QAction* m_actNew = nullptr;
    QAction* m_actOpen = nullptr;
    QAction* m_actSave = nullptr;
    QAction* m_actSaveAs = nullptr;
    QAction* m_actImport = nullptr;
    QAction* m_actClose = nullptr;
    QAction* m_actExit = nullptr;
    QAction* m_actUndo = nullptr;
    QAction* m_actRedo = nullptr;
    QAction* m_actRemove = nullptr;
    QAction* m_actFindMissing = nullptr;
    QAction* m_actSettings = nullptr;
    QAction* m_actPlay = nullptr;
    QAction* m_actSplit = nullptr;
    QAction* m_actDeleteClips = nullptr;
    QAction* m_actRippleDelete = nullptr;
    QAction* m_actPrevFrame = nullptr;
    QAction* m_actNextFrame = nullptr;
    QAction* m_actHome = nullptr;
    QAction* m_actEnd = nullptr;
    QAction* m_actSnap = nullptr;
    QAction* m_actZoomIn = nullptr;
    QAction* m_actZoomOut = nullptr;
    QAction* m_actZoomFit = nullptr;
    QAction* m_actAddText = nullptr;
    QAction* m_actAddRect = nullptr;
    QAction* m_actAddEllipse = nullptr;
    QAction* m_actAddStar = nullptr;
    QAction* m_actAddPolygon = nullptr;
    QAction* m_actAddSolid = nullptr;
    QAction* m_actAddAdjustment = nullptr;
    QAction* m_actAddCamera = nullptr;
    QAction* m_actFromTemplate = nullptr;
    QAction* m_actSaveTemplate = nullptr;
    QAction* m_actAutoEdit = nullptr;
    QAction* m_actLogoStudio = nullptr;
    QAction* m_actExport = nullptr;
    QAction* m_actNormalize = nullptr;
    QMenu* m_toolsMenu = nullptr;
    std::unique_ptr<AiService> m_ai;
    QHash<QString, ClipAnalysis> m_clipAnalyses; // path|size|mtime -> analysis
    struct VideoMatteJob;
    std::unique_ptr<VideoMatteJob> m_matte;
    void finishVideoMatte();
    void startBackgroundJob(std::unique_ptr<VideoMatteJob> job); // status bar progress + Cancel
    void releaseAiModels();
    void onTrackSound(const QString& trackId);
public:
    // Sets an audio track's own sound (one undo step).
    bool setTrackSound(const QString& trackId, double volumeDb, double pan, double eqLow, double eqMid, double eqHigh);
private:
    // Starts loading a model while a dialog is open (see AiService::warmUp).
    void warmUpAi(const QString& task, const QString& path);
    QList<QFuture<void>> m_warming;
    QString m_lastAutoStyle;
    // What the last template video did (for the Auto Edit show).
    struct CreateReport {
        QHash<QString, ClipAnalysis> moments;
        QHash<QString, QString> leftOut; // media id -> reason
        QHash<QString, QString> roles;   // media id -> story role
        QString storyWhy;                // the brain's story, in one sentence ("" = by the rules)
        double bpm = 0;
        QStringList notes;
    } m_createReport;
    void showAutoEditing(const AutoEditRequest& r, const TemplateDef& tpl, const QString& why, const QStringList& ids);
    QHash<QString, SpeechWords> m_autoSpeech; // media id -> words (last Auto Edit)
    // Talking-video mode: picture clip id -> what is said in it, and the
    // lines for the show's choice card (empty when not a talk).
    // The last Auto Edit (for "Change it"), and the project it was made in.
    AutoEditRequest m_lastAutoRequest;
    QPointer<Project> m_autoProject;
    QString m_lastAutoStyleName;
    bool runAutoEdit(const AutoEditRequest& r, bool inPlace, const QString& undoText);
    // Everything pushed since `start` becomes one undo step (tracks and canvas).
    void collapseUndo(int start, const ProjectSettings& settingsBefore, const QString& text);
    void applyAutoTweaks(const AutoEditRequest& r);
    void readAutoTweaks(AutoEditRequest& r) const;
    void showChangePanel(const QString& result);
    QString rebuildAutoEdit(const AutoEditRequest& r, const QString& text, int lengthCheck, bool styleResult);
    // The look (step 3): background, text behind the people, effects,
    // particles, logo, movement. Returns notes (e.g. a missing model).
    QString applyAutoExtras(const AutoEditRequest& r, bool withMotion = true);
    // Changes only the look (no new edit unless the movement changes). One undo step.
    QString changeLook(const AutoEditRequest& r, const QString& text);
    // Asks for what a wish needs: a file ("music", "background", "logo") or the words ("text").
    QString askForLook(const QString& kind);
    // The people of a clip as a mask video / image (made once, cached).
    // Returns an error, or "" with the mask's media id.
    QString ensurePeopleMask(const QString& mediaId, QString* maskId);
    // How sharp each place is for a camera blur (white = in focus): needs the
    // depth model too. Same returns.
    QString ensureFocusMap(const QString& mediaId, QString* mapId);
    QString ensureMediaMap(const QString& mediaId, bool focus, QString* id);
    double behindTextY(const QVector<std::pair<Clip, QString>>& clips, QSize canvas, QSizeF box, bool vertical) const;
    QString m_extrasNote;
    QStringList talkSentencesOnTimeline() const;
    QHash<QString, QString> m_talkText;
    QStringList m_talkLines;
    // A talk (one person speaking through most of the clips) edited by its
    // sentences; false when the clips are not a talk.
    // The AI's rating of each sentence (0 says nothing .. 10 key point), or
    // empty without the brain model. Remembered: a change asks only once.
    QVector<int> brainRatings(const QVector<TalkSentence>& sentences);
    // A typed wish the rules don't fully understand, read by the brain
    // (any words, any language). Empty without the brain.
    QVector<EditWish> brainWishes(const QString& prompt, QStringList* commands);
    // The rules first; what they don't understand goes to the brain.
    QVector<EditWish> readWishes(const QString& prompt, bool* byBrain, QStringList* commands);
    QString applyWishList(const QVector<EditWish>& wishes, const QString& prompt, bool byBrain, const QStringList& commands,
                          const std::function<QString(const QString& kind)>& ask);
    // Instructions given with a new Auto Edit: what can be set before the
    // edit goes into `r`; what needs the finished video (a length for a
    // non-talk video) goes to `later`. Returns one line per instruction.
    struct OwnLook {
        bool effects = false, particles = false, motion = false; // the user chose these (the brain keeps out)
    };
    QStringList followInstructions(AutoEditRequest& r, QVector<EditWish>* later, OwnLook* own);
    QString m_instructionsAnswer;
    // The style and the look of a new edit, by the brain (invalid without it).
    // The clips in words for the brain (what they show, faces, movement, what is said).
    QVector<ClipWords> clipWords(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses, bool* anyWords = nullptr);
    // Asks the brain (cached on disk by question); "" when there is no usable answer.
    QString askBrain(const BrainAsk& ask, const QString& tag, const QString& busyText,
                     const std::function<bool(const QString&)>& usable);
    // The story of the clips by the brain (not valid: the rules decide).
    StoryChoice brainStory(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses,
                           const QString& templateIdOrCategory, const QString& title);
    // Style, look and story in one question (Auto Edit with 3-24 clips).
    EditPlan brainPlan(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses, const AutoEditRequest& r,
                       const QStringList& styles);
    struct PlannedStory {
        QStringList ids;
        StoryChoice story;
    } m_plannedStory; // from brainPlan, used when the video is made
    LookChoice brainLook(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses, const AutoEditRequest& r,
                         const QStringList& styles);
    // CLIP words for what a clip shows (sceneWords), computed once.
    QVector<QVector<float>> m_sceneEmbeddings;
    QString m_sceneDir;
    QHash<QByteArray, QVector<int>> m_brainRatings;
    bool autoEditTalk(const AutoEditRequest& r, const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses,
                      int vertical);
    double m_autoShowSpeed = 1.0;
    bool m_forceAutoShow = false;
    int m_lastShowSteps = 0;
    QAction* m_actDuck = nullptr;
    QAction* m_actDetectBeats = nullptr;
    QMenu* m_particleMenu = nullptr;
    QMenu* m_recentMenu = nullptr;
    QMenu* m_workspaceMenu = nullptr;
    QMenu* m_windowMenu = nullptr;
};

} // namespace mf
