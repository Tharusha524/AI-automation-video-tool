#include "MainWindow.h"
#include "FaceMarkDialog.h"

#include "MotionPath.h"
#include "SaveTemplateDialog.h"
#include "SmartClips.h"
#include "AutoEditShow.h"
#include "ChangeItPanel.h"
#include "EditWishes.h"
#include "Brain.h"
#include "MotionPresets.h"
#include "Particles.h"
#include "LensFocus.h"
#include "VideoMatte.h"
#include "TalkEdit.h"
#include "VideoDecoder.h"
#include "VideoMatte.h"

#include "AiDialogs.h"
#include "AiService.h"
#include "AppPaths.h"
#include "AudioAnalysis.h"
#include "AudioDecoder.h"
#include "AudioGain.h"
#include "AudioMixer.h"
#include "AppSettings.h"
#include "AutosaveManager.h"
#include "HomePage.h"
#include "InspectorPanel.h"
#include "Logger.h"
#include "MediaImporter.h"
#include "MediaLibraryPanel.h"
#include "MediaProbe.h"
#include "MediaRelinker.h"
#include "ClipInspector.h"
#include "Effects.h"
#include "EffectsPanel.h"
#include "ExportDialog.h"
#include "LayerOps.h"
#include "LogoRevealStudio.h"
#include "KeyframeEditor.h"
#include "Layers.h"
#include "MonitorPanel.h"
#include "PlaybackEngine.h"
#include "Particles.h"
#include "Proxy.h"
#include "SceneDetect.h"
#include "Subtitles.h"
#include "RenderQueue.h"
#include "RenderQueuePanel.h"
#include "TimelineCommands.h"
#include "TimelinePanel.h"
#include "TimelineWidget.h"
#include "Waveform.h"
#include "NewProjectDialog.h"
#include "ProjectCommands.h"
#include "ProjectStore.h"
#include "SettingsDialog.h"
#include "TemplateEngine.h"
#include "TemplateWizard.h"
#include "ThumbnailCache.h"
#include "ViewerPanel.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFutureWatcher>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QRegularExpression>
#include <QDateTime>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QScopeGuard>
#include <QInputDialog>
#include <QFontMetricsF>
#include <QFont>
#include <QPainter>
#include <QLabel>
#include <QListView>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QStackedWidget>
#include <QtMath>
#include <QTabWidget>
#include <QTime>
#include <QToolButton>
#include <QVBoxLayout>
#include <QDialogButtonBox>
#include <QTextBrowser>
#include <QThreadPool>
#include <QUrl>
#include <QtConcurrent>

#include <numeric>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

// Resources compiled into this static library must be registered explicitly.
static void initAboutResources() { Q_INIT_RESOURCE(about); }

namespace mf {

namespace {
Clip subtitleClip(const SubtitleSegment& s, QSize canvas);
double captionSize(QSize canvas); // normal caption size and position (PosY) on this canvas
double captionY(QSize canvas);
bool isCaption(const Clip& c) { return c.kind == ClipKind::Text && c.content.contains(QLatin1String(kSubtitleKey)); }

// Auto Edit and each "Change it" change: one undo step, the canvas included.
class AutoEditCommand : public Command {
public:
    AutoEditCommand(Project* p, QString text, ProjectSettings before, QVector<Track> after)
        : m_project(p), m_text(std::move(text)), m_settingsBefore(std::move(before)), m_settingsAfter(p->settings()),
          m_before(p->timeline()->tracks()), m_after(std::move(after))
    {
    }
    QString text() const override { return m_text; }
    void redo() override
    {
        m_project->setSettings(m_settingsAfter);
        m_project->timeline()->setTracks(m_after);
    }
    void undo() override
    {
        m_project->setSettings(m_settingsBefore);
        m_project->timeline()->setTracks(m_before);
    }

private:
    Project* m_project;
    QString m_text;
    ProjectSettings m_settingsBefore, m_settingsAfter;
    QVector<Track> m_before, m_after;
};
} // namespace

// ------------------------------------------------------- video background removal
struct MainWindow::VideoMatteJob {
    QString clipId, mediaId, outPath, name;
    bool portrait = false; // "Animate this picture" (else background removal)
    const Project* project = nullptr; // the project the job belongs to
    Flicks from = 0;
    std::atomic<bool> cancel{false};
    std::atomic<int> progress{0};
    QFuture<VideoMatteResult> future;
    QFutureWatcher<VideoMatteResult> watcher;
    QTimer ticker;
    QLabel* label = nullptr;
    QToolButton* stop = nullptr;
};


void enableDarkTitleBar(QWidget* window)
{
#ifdef Q_OS_WIN
    // Windows 10 20H1+ / Windows 11. Silently ignored on older builds.
    constexpr DWORD kUseImmersiveDarkMode = 20;
    const BOOL on = TRUE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()), kUseImmersiveDarkMode, &on, sizeof(on));
#else
    Q_UNUSED(window);
#endif
}

MainWindow::MainWindow(AppSettings& settings, QWidget* parent)
    : QMainWindow(parent), m_settings(settings), m_session(settings.folder(Folder::Sessions))
{
    initAboutResources();
    setWindowTitle(QStringLiteral("MotionForge Studio"));
    setAcceptDrops(true);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);
    resize(1440, 860);

    m_thumbs = new ThumbnailCache(settings.folder(Folder::Cache), this);
    m_importer = new MediaImporter(m_thumbs, this);
    m_autosave = new AutosaveManager(settings.folder(Folder::Autosave), this);
    m_waves = new WaveformCache(settings.folder(Folder::Cache), this);
    m_proxies = new ProxyManager(settings.folder(Folder::Proxies), this);
    m_engine = new PlaybackEngine(this);
    m_beatCache = std::make_unique<BeatCache>(settings.folder(Folder::Cache));
    m_renderQueue = new RenderQueue(this);
    m_renderQueue->setBenchmark(settings.encoderBenchmark());

    m_central = new QStackedWidget(this);
    m_home = new HomePage(settings, m_central);
    m_monitorTabs = new QTabWidget(m_central);
    m_monitorTabs->setDocumentMode(true);
    m_monitor = new MonitorPanel(m_engine, m_monitorTabs);
    m_viewer = new ViewerPanel(m_monitorTabs);
    m_monitorTabs->addTab(m_monitor, tr("Program"));
    m_monitorTabs->addTab(m_viewer, tr("Source"));
    m_central->addWidget(m_home);
    m_central->addWidget(m_monitorTabs);
    setCentralWidget(m_central);

    m_contextTimer.setSingleShot(true);
    m_contextTimer.setInterval(15); // coalesce bursts of edits into one rebuild
    connect(&m_contextTimer, &QTimer::timeout, this, &MainWindow::rebuildRenderContext);

    createActions();
    createDocks();
    createMenus();
    createStatusBar();

    if (!restoreGeometry(settings.windowGeometry()))
        setWindowState(Qt::WindowMaximized); // first launch: fit any screen size
    m_workspaceLayout = settings.windowState();
    enableDarkTitleBar(this);

    connect(m_home, &HomePage::newProjectRequested, this, &MainWindow::onNewProject);
    connect(m_home, &HomePage::openProjectRequested, this, &MainWindow::onOpenProject);
    connect(m_home, &HomePage::templateRequested, this, &MainWindow::onCreateFromTemplate);
    connect(m_home, &HomePage::autoEditRequested, this, &MainWindow::onAutoEdit);
    connect(m_home, &HomePage::logoStudioRequested, this, &MainWindow::onLogoRevealStudio);
    connect(m_renderQueue, &RenderQueue::benchmarkUpdated, this,
            [this] { m_settings.setEncoderBenchmark(m_renderQueue->benchmark()); });
    connect(m_renderQueue, &RenderQueue::jobChanged, this, &MainWindow::updateRenderStatus);
    connect(m_renderQueue, &RenderQueue::jobChanged, this, [this](int id) {
        // Remember the partial file while an export runs (crash cleanup).
        const RenderQueue::Job* j = m_renderQueue->job(id);
        if (!j || (j->status != RenderQueue::Status::Rendering && j->status != RenderQueue::Status::Testing))
            return;
        const QString part = j->settings.outputPath + QStringLiteral(".part");
        QStringList list = m_settings.exportsInProgress();
        if (!list.contains(part)) {
            list << part;
            m_settings.setExportsInProgress(list);
        }
    });
    connect(m_renderQueue, &RenderQueue::jobFinished, this, [this](int id) {
        if (const RenderQueue::Job* j = m_renderQueue->job(id)) {
            QStringList list = m_settings.exportsInProgress();
            list.removeAll(j->settings.outputPath + QStringLiteral(".part"));
            m_settings.setExportsInProgress(list);
        }
    });
    cleanupInterruptedExports();
    connect(m_renderQueue, &RenderQueue::jobFinished, this, &MainWindow::onExportFinished);
    connect(m_home, &HomePage::openRecentRequested, this, &MainWindow::openProject);
    connect(m_importer, &MediaImporter::batchFinished, this, &MainWindow::onImportFinished);
    connect(m_importer, &MediaImporter::progress, this, [this](int done, int total) {
        m_progress->setMaximum(std::max(1, total));
        m_progress->setValue(done);
    });
    connect(m_autosave, &AutosaveManager::autosaved, this, [this](const QString&) {
        m_autosaveLabel->setText(tr("Autosaved %1").arg(QTime::currentTime().toString(QStringLiteral("HH:mm"))));
        updateSession();
    });
    connect(m_autosave, &AutosaveManager::autosaveFailed, this,
            [this](const QString& e) { statusBar()->showMessage(tr("Autosave failed: %1").arg(e), 8000); });

    // Playback <-> timeline <-> monitor
    TimelineWidget* tl = m_timelinePanel->timeline();
    connect(tl, &TimelineWidget::seekRequested, this, [this](qint64 t) {
        m_monitorTabs->setCurrentWidget(m_monitor);
        m_engine->seek(t);
    });
    connect(m_engine, &PlaybackEngine::positionChanged, tl, [tl](qint64 t) { tl->setPlayhead(t); });
    connect(m_engine, &PlaybackEngine::playingChanged, this, [this](bool playing) {
        if (playing)
            m_monitorTabs->setCurrentWidget(m_monitor);
        m_actPlay->setText(playing ? tr("Pause") : tr("Play"));
    });
    connect(tl, &TimelineWidget::selectionChanged, this, &MainWindow::onTimelineSelectionChanged);
    connect(tl, &TimelineWidget::trackSoundRequested, this, &MainWindow::onTrackSound);
    connect(m_engine, &PlaybackEngine::positionChanged, this, [this](qint64 t) {
        m_clipInspector->setTime(t);
        m_keyframes->setPlayhead(t);
        updateGizmo();
    });
    connect(m_keyframes, &KeyframeEditor::seekRequested, m_engine, [this](qint64 t) { m_engine->seek(t); });
    FrameView* view = m_monitor->view();
    connect(view, &FrameView::layerPicked, this, &MainWindow::onLayerPicked);
    connect(view, &FrameView::transformDrag, this, &MainWindow::onTransformDrag);
    connect(view, &FrameView::handleDragged, this, &MainWindow::onHandleDragged);
    connect(view, &FrameView::penInput, this, [this](QPointF canvas, int phase) {
        const RenderContextPtr ctx = m_engine->context();
        path_edit::LayerSpace space;
        if (!m_project || !ctx || m_pen.clipId.isEmpty() ||
            !path_edit::layerSpace(*ctx, m_pen.clipId, m_engine->position(), space)) {
            if (phase == 0)
                statusBar()->showMessage(tr("The layer isn't visible at the playhead: move the playhead onto it."), 4000);
            return;
        }
        const double scale = m_monitor->view()->canvasToView().m11();
        const double closeDistance = 10.0 / (scale > 0 ? scale : 1.0);
        if (path_edit::penInput(*m_project, space, m_pen, m_engine->position(), canvas, phase, closeDistance))
            finishPenMask();
        else
            updateGizmo();
    });
    connect(view, &FrameView::penFinished, this, &MainWindow::finishPenMask);
    connect(m_clipInspector, &ClipInspector::penMaskRequested, this, &MainWindow::startPenMask);
    connect(m_effectsPanel, &EffectsPanel::applyRequested, this, [this](const QString& kind, const QString& id) {
        const QStringList sel = m_timelinePanel->timeline()->selectedClips();
        for (const QString& clipId : sel)
            applyEffectTo(clipId, kind, id, false);
    });
    connect(tl, &TimelineWidget::effectDropped, this,
            [this](const QString& clipId, const QString& kind, const QString& id, bool nearEnd) {
                applyEffectTo(clipId, kind, id, nearEnd);
            });
    connect(m_monitor, &MonitorPanel::previewScaleChanged, m_engine, &PlaybackEngine::setPreviewScale);
    connect(m_monitor, &MonitorPanel::useProxiesChanged, this, [this] { m_contextTimer.start(); });
    connect(m_proxies, &ProxyManager::progress, this, [this](const QString& id, double f) {
        const MediaItem* m = m_project ? m_project->findMedia(id) : nullptr;
        if (m)
            statusBar()->showMessage(tr("Creating proxy for %1: %2%").arg(m->displayName()).arg(int(f * 100)), 2000);
    });
    connect(m_proxies, &ProxyManager::finished, this, [this](const QString& id, bool ok, const QString& err) {
        const MediaItem* m = m_project ? m_project->findMedia(id) : nullptr;
        if (m)
            statusBar()->showMessage(ok ? tr("Proxy ready: %1").arg(m->displayName())
                                        : tr("Proxy failed for %1: %2").arg(m->displayName(), err),
                                     6000);
        m_contextTimer.start();
    });

    m_session.begin();
    applySettings();
    // Models from the AI pack (or put in the Models folder) are ready to use.
    const QStringList models = autoConfigureModels(m_settings);
    if (!models.isEmpty())
        qInfo().noquote() << "AI models set up automatically:" << models.join(QStringLiteral(", "));
    showHome();
    updateActions();
}

MainWindow::~MainWindow()
{
    for (QFuture<void>& f : m_warming) // models loading in the background use the AI plugin
        f.waitForFinished();
    if (m_matte) { // stop a running background removal before anything it uses goes away
        m_matte->cancel = true;
        m_matte->future.waitForFinished();
        m_matte.reset();
    }
    m_engine->pause();
    m_proxies->cancelAll();
    m_importer->cancel();
    m_autosave->setProject(nullptr);
    m_library->setProject(nullptr);
    m_inspector->setProject(nullptr);
    m_project.reset();
    m_session.endCleanly(); // reached only on a normal exit, never after a crash
}

// =================================================================== setup
void MainWindow::createActions()
{
    auto make = [this](const QString& text, const QKeySequence& key, auto slot) {
        auto* a = new QAction(text, this);
        if (!key.isEmpty())
            a->setShortcut(key);
        connect(a, &QAction::triggered, this, slot);
        return a;
    };
    m_actNew = make(tr("&New Project…"), QKeySequence::New, &MainWindow::onNewProject);
    m_actOpen = make(tr("&Open Project…"), QKeySequence::Open, &MainWindow::onOpenProject);
    m_actFromTemplate = make(tr("Create Video from &Template…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N),
                             &MainWindow::onCreateFromTemplate);
    m_actLogoStudio = make(tr("&Logo Reveal Studio…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L),
                           &MainWindow::onLogoRevealStudio);
    m_actSaveTemplate = make(tr("Save Timeline as Te&mplate…"), QKeySequence(), &MainWindow::onSaveAsTemplate);
    m_actAutoEdit = make(tr("&Auto Edit (one click)…"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_A), &MainWindow::onAutoEdit);
    m_actAutoEdit->setStatusTip(tr("Give your clips and music: MotionForge edits the whole video"));
    m_actSaveTemplate->setStatusTip(tr("Reuse this video's design: texts, pictures, colours and music become inputs"));
    m_actSave = make(tr("&Save"), QKeySequence::Save, [this] { saveProject(); });
    m_actSaveAs = make(tr("Save &As…"), QKeySequence::SaveAs, &MainWindow::onSaveAs);
    m_actImport = make(tr("&Import Media…"), QKeySequence(Qt::CTRL | Qt::Key_I), &MainWindow::onImport);
    m_actExport = make(tr("&Export Video…"), QKeySequence(Qt::CTRL | Qt::Key_M), &MainWindow::onExport);
    m_actClose = make(tr("&Close Project"), QKeySequence(Qt::CTRL | Qt::Key_W), [this] { closeProject(); });
    m_actExit = make(tr("E&xit"), QKeySequence(Qt::CTRL | Qt::Key_Q), [this] { close(); });

    m_actUndo = make(tr("&Undo"), QKeySequence::Undo, [this] {
        if (m_project) m_project->undoStack()->undo();
    });
    m_actRedo = make(tr("&Redo"), QKeySequence(), [this] {
        if (m_project) m_project->undoStack()->redo();
    });
    m_actRedo->setShortcuts({QKeySequence(Qt::CTRL | Qt::Key_Y), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    m_actRemove = make(tr("Remove from Project"), QKeySequence::Delete,
                       [this] { onRemoveMedia(m_library->selectedIds()); });
    m_actFindMissing = make(tr("Find Missing Media…"), QKeySequence(), &MainWindow::onFindMissing);
    m_actSettings = make(tr("Se&ttings…"), QKeySequence(Qt::CTRL | Qt::Key_Comma), &MainWindow::onSettings);

    // Timeline & playback
    m_actPlay = make(tr("Play"), QKeySequence(Qt::Key_Space), [this] { m_engine->togglePlay(); });
    m_actSplit = make(tr("Split at Playhead"), QKeySequence(Qt::Key_S), [this] { splitAtPlayhead(); });
    m_actSplit->setShortcuts({QKeySequence(Qt::Key_S), QKeySequence(Qt::CTRL | Qt::Key_K)});
    m_actDeleteClips = make(tr("Delete Clips"), QKeySequence::Delete, [this] {
        if (m_project)
            timeline_ops::deleteClips(*m_project, m_timelinePanel->timeline()->selectedClips(), false);
    });
    m_actRippleDelete = make(tr("Ripple Delete"), QKeySequence(Qt::SHIFT | Qt::Key_Delete), [this] {
        if (m_project)
            timeline_ops::deleteClips(*m_project, m_timelinePanel->timeline()->selectedClips(), true);
    });
    m_actPrevFrame = make(tr("Previous Frame"), QKeySequence(Qt::Key_Left), [this] { m_engine->stepFrames(-1); });
    m_actNextFrame = make(tr("Next Frame"), QKeySequence(Qt::Key_Right), [this] { m_engine->stepFrames(1); });
    m_actHome = make(tr("Go to Start"), QKeySequence(Qt::Key_Home), [this] { m_engine->seek(0); });
    m_actEnd = make(tr("Go to End"), QKeySequence(Qt::Key_End), [this] { m_engine->seek(m_engine->duration()); });
    m_actSnap = make(tr("Snapping"), QKeySequence(Qt::Key_N), [this](bool on) { m_timelinePanel->timeline()->setSnapping(on); });
    m_actSnap->setCheckable(true);
    m_actSnap->setChecked(true);
    m_actZoomIn = make(tr("Zoom In"), QKeySequence(Qt::Key_Equal), [this] { m_timelinePanel->timeline()->zoomIn(); });
    m_actZoomOut = make(tr("Zoom Out"), QKeySequence(Qt::Key_Minus), [this] { m_timelinePanel->timeline()->zoomOut(); });
    m_actZoomFit = make(tr("Zoom to Fit"), QKeySequence(Qt::SHIFT | Qt::Key_Z), [this] { m_timelinePanel->timeline()->zoomToFit(); });
    m_actNormalize = make(tr("Normalize Loudness (−14 LUFS)"), QKeySequence(), [this] {
        const QStringList ids = audioClipsOf(m_timelinePanel->timeline()->selectedClips());
        if (ids.isEmpty()) {
            statusBar()->showMessage(tr("Select one or more audio clips (or video clips with sound) first."), 6000);
            return;
        }
        const int n = normalizeLoudness(ids);
        statusBar()->showMessage(tr("Normalized %n clip(s) to −14 LUFS (the YouTube / Spotify level).", nullptr, n), 6000);
    });
    m_actDuck = make(tr("Duck Music Under Voice"), QKeySequence(), [this] {
        const QStringList ids = audioClipsOf(m_timelinePanel->timeline()->selectedClips());
        if (ids.isEmpty()) {
            statusBar()->showMessage(tr("Select the music clip(s) first; the other audio clips are treated as voice."), 6000);
            return;
        }
        const int n = duckMusicUnderVoice(ids);
        statusBar()->showMessage(n > 0 ? tr("Music lowered by 12 dB during %n speech passage(s). Edit the volume keyframes to adjust.", nullptr, n)
                                       : tr("No speech found in the other audio clips."), 8000);
    });
    m_actDetectBeats = make(tr("Detect Beats in Music"), QKeySequence(), [this] {
        const int n = detectBeatsInTimeline();
        statusBar()->showMessage(n > 0 ? tr("Beat markers added to %n music file(s). Clips now snap to the beats.", nullptr, n)
                                       : tr("No music clips without beat markers on the audio tracks."), 6000);
    });

    // Layers
    m_actAddText = make(tr("Add Text"), QKeySequence(Qt::Key_T), [this] {
        TextStyle s;
        s.in.type = TextAnimation::Type::SlideUp;
        s.in.unit = TextAnimation::Unit::Character;
        s.in.easing = Easing::expoOut();
        s.in.duration = 0.6;
        s.out.type = TextAnimation::Type::Fade;
        s.out.duration = 0.4;
        s.out.stagger = 0.02;
        addLayer(ClipKind::Text, s.toJson());
    });
    m_actAddRect = make(tr("Rectangle"), QKeySequence(), [this] { addLayer(ClipKind::Shape, ShapeStyle().toJson()); });
    m_actAddEllipse = make(tr("Ellipse"), QKeySequence(), [this] {
        ShapeStyle s;
        s.type = ShapeStyle::Type::Ellipse;
        s.width = s.height = 400;
        addLayer(ClipKind::Shape, s.toJson());
    });
    m_actAddStar = make(tr("Star"), QKeySequence(), [this] {
        ShapeStyle s;
        s.type = ShapeStyle::Type::Star;
        s.width = s.height = 400;
        s.fill = 0xFFFFC107;
        addLayer(ClipKind::Shape, s.toJson());
    });
    m_actAddPolygon = make(tr("Polygon"), QKeySequence(), [this] {
        ShapeStyle s;
        s.type = ShapeStyle::Type::Polygon;
        s.points = 6;
        s.width = s.height = 400;
        s.fill = 0xFF3FB980;
        addLayer(ClipKind::Shape, s.toJson());
    });
    m_actAddSolid = make(tr("Add Solid Colour"), QKeySequence(), [this] { addLayer(ClipKind::Solid, SolidStyle().toJson()); });
    m_actAddAdjustment = make(tr("Add Adjustment Layer"), QKeySequence(), [this] { addLayer(ClipKind::Adjustment, {}); });
    m_actAddCamera = make(tr("Add Camera"), QKeySequence(), [this] { addLayer(ClipKind::Camera, {}); });
}

void MainWindow::createDocks()
{
    m_library = new MediaLibraryPanel(m_thumbs, this);
    m_libraryDock = new QDockWidget(tr("Media Library"), this);
    m_libraryDock->setObjectName(QStringLiteral("dock.mediaLibrary"));
    m_libraryDock->setWidget(m_library);
    addDockWidget(Qt::LeftDockWidgetArea, m_libraryDock);

    m_effectsPanel = new EffectsPanel(this);
    m_effectsDock = new QDockWidget(tr("Effects"), this);
    m_effectsDock->setObjectName(QStringLiteral("dock.effects"));
    m_effectsDock->setWidget(m_effectsPanel);
    addDockWidget(Qt::LeftDockWidgetArea, m_effectsDock);
    tabifyDockWidget(m_libraryDock, m_effectsDock);
    m_libraryDock->raise();

    m_inspector = new InspectorPanel(this);
    m_clipInspector = new ClipInspector(this);
    m_inspectorStack = new QStackedWidget(this);
    m_inspectorStack->addWidget(m_inspector);
    m_inspectorStack->addWidget(m_clipInspector);
    m_inspectorDock = new QDockWidget(tr("Inspector"), this);
    m_inspectorDock->setObjectName(QStringLiteral("dock.inspector"));
    m_inspectorDock->setWidget(m_inspectorStack);
    addDockWidget(Qt::RightDockWidgetArea, m_inspectorDock);

    m_timelinePanel = new TimelinePanel(m_thumbs, m_waves, this);
    m_timelineDock = new QDockWidget(tr("Timeline"), this);
    m_timelineDock->setObjectName(QStringLiteral("dock.timeline"));
    m_timelineDock->setWidget(m_timelinePanel);
    addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);

    m_keyframes = new KeyframeEditor(this);
    m_animDock = new QDockWidget(tr("Animation Curves"), this);
    m_animDock->setObjectName(QStringLiteral("dock.animation"));
    m_animDock->setWidget(m_keyframes);
    addDockWidget(Qt::BottomDockWidgetArea, m_animDock);
    splitDockWidget(m_timelineDock, m_animDock, Qt::Horizontal);

    m_queuePanel = new RenderQueuePanel(m_renderQueue, this);
    m_queueDock = new QDockWidget(tr("Render Queue"), this);
    m_queueDock->setObjectName(QStringLiteral("dock.renderQueue"));
    m_queueDock->setWidget(m_queuePanel);
    addDockWidget(Qt::BottomDockWidgetArea, m_queueDock);
    tabifyDockWidget(m_animDock, m_queueDock);
    m_animDock->raise();

    m_changePanel = new ChangeItPanel(this);
    m_changeDock = new QDockWidget(tr("Change it"), this);
    m_changeDock->setObjectName(QStringLiteral("dock.changeIt"));
    m_changeDock->setWidget(m_changePanel);
    addDockWidget(Qt::RightDockWidgetArea, m_changeDock);
    tabifyDockWidget(m_inspectorDock, m_changeDock);
    m_changeDock->hide(); // shown after an Auto Edit
    connect(m_changePanel, &ChangeItPanel::changeRequested, this, [this](AutoChange c) {
        QString file;
        if (c == AutoChange::MusicChange) {
            file = QFileDialog::getOpenFileName(this, tr("Choose Music"), QString(),
                                                tr("Audio (*.mp3 *.wav *.m4a *.aac *.flac *.ogg *.opus)"));
            if (file.isEmpty())
                return;
        }
        m_changePanel->setBusy(true);
        const QString result = changeAutoEdit(c, file);
        m_changePanel->setBusy(false);
        m_changePanel->setResult(result);
    });
    connect(m_changePanel, &ChangeItPanel::promptRequested, this, [this](const QString& text) {
        m_changePanel->setBusy(true);
        m_changePanel->setResult(tr("Working on: %1…").arg(text));
        const QString result = applyWishes(text, [this](const QString& kind) {
            return askForLook(kind);
        });
        m_changePanel->setBusy(false);
        m_changePanel->setResult(result);
    });
    connect(m_changePanel, &ChangeItPanel::undoRequested, this, [this] {
        if (!m_project || !m_project->undoStack()->canUndo())
            return m_changePanel->setResult(tr("Nothing to undo."));
        const QString text = m_project->undoStack()->undoText();
        m_project->undoStack()->undo();
        m_changePanel->setResult(tr("Undone: %1").arg(text));
    });

    resizeDocks({m_libraryDock, m_inspectorDock}, {420, 320}, Qt::Horizontal);

    // Editing keys act on the timeline only while it (or the monitor) has focus,
    // so Delete in the library still removes media and typing in fields works.
    for (QAction* a : {m_actDeleteClips, m_actRippleDelete, m_actPrevFrame, m_actNextFrame, m_actHome, m_actEnd,
                       m_actZoomIn, m_actZoomOut, m_actZoomFit}) {
        a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        m_timelinePanel->addAction(a);
    }
    for (QAction* a : {m_actPrevFrame, m_actNextFrame, m_actHome, m_actEnd})
        m_monitor->addAction(a);
    m_monitor->setFocusPolicy(Qt::ClickFocus);
    m_timelinePanel->timeline()->setSnapping(true);
    m_timelinePanel->timeline()->setBeatLookup([this](const MediaItem& m) { return beatsFor(m); });

    // Delete key works only while the library has focus (not in text fields elsewhere).
    m_actRemove->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_library->view()->addAction(m_actRemove);

    connect(m_clipInspector, &ClipInspector::normalizeRequested, this, [this](const QString& id) {
        if (normalizeLoudness({id}) > 0)
            statusBar()->showMessage(tr("Volume set for −14 LUFS."), 5000);
        else
            statusBar()->showMessage(tr("Already at −14 LUFS, or the clip has no measurable sound."), 5000);
    });
    connect(m_library, &MediaLibraryPanel::importRequested, this, &MainWindow::onImport);
    connect(m_library, &MediaLibraryPanel::filesDropped, this, &MainWindow::importFiles);
    connect(m_library, &MediaLibraryPanel::currentMediaChanged, this, &MainWindow::onCurrentMediaChanged);
    connect(m_library, &MediaLibraryPanel::removeRequested, this, &MainWindow::onRemoveMedia);
    connect(m_library, &MediaLibraryPanel::relinkRequested, this, &MainWindow::onRelinkMedia);
    connect(m_library, &MediaLibraryPanel::findMissingRequested, this, &MainWindow::onFindMissing);
    connect(m_library, &MediaLibraryPanel::revealRequested, this, &MainWindow::onRevealMedia);
    connect(m_library, &MediaLibraryPanel::appendToTimelineRequested, this, &MainWindow::appendToTimeline);
    connect(m_library, &MediaLibraryPanel::animateRequested, this, &MainWindow::onAnimatePicture);
    connect(m_library, &MediaLibraryPanel::proxyRequested, this, [this](const QString& id, bool create) {
        const MediaItem* m = m_project ? m_project->findMedia(id) : nullptr;
        if (!m)
            return;
        if (create) {
            m_proxies->request(*m);
            statusBar()->showMessage(tr("Creating proxy for %1 in the background…").arg(m->displayName()), 4000);
        } else {
            m_proxies->remove(*m);
            m_contextTimer.start();
        }
    });
}

void MainWindow::createMenus()
{
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(m_actNew);
    file->addAction(m_actOpen);
    file->addAction(m_actAutoEdit);
    file->addAction(m_actFromTemplate);
    file->addAction(m_actLogoStudio);
    file->addAction(m_actSaveTemplate);
    file->addAction(tr("Manage My &Templates…"), this, [this] {
        TemplateManagerDialog dlg(QDir(AppPaths::dataRoot()).filePath(QStringLiteral("Templates")), this);
        enableDarkTitleBar(&dlg);
        dlg.exec();
    });
    m_recentMenu = file->addMenu(tr("Open &Recent"));
    file->addSeparator();
    file->addAction(m_actSave);
    file->addAction(m_actSaveAs);
    file->addSeparator();
    file->addAction(m_actImport);
    file->addAction(m_actExport);
    file->addSeparator();
    file->addAction(m_actClose);
    file->addAction(m_actExit);
    connect(m_recentMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentMenu);

    QMenu* edit = menuBar()->addMenu(tr("&Edit"));
    edit->addAction(m_actUndo);
    edit->addAction(m_actRedo);
    edit->addSeparator();
    edit->addAction(m_actRemove);
    edit->addAction(m_actFindMissing);
    edit->addSeparator();
    edit->addAction(m_actSettings);

    QMenu* tlMenu = menuBar()->addMenu(tr("&Timeline"));
    tlMenu->addAction(m_actPlay);
    tlMenu->addAction(m_actHome);
    tlMenu->addAction(m_actEnd);
    tlMenu->addAction(m_actPrevFrame);
    tlMenu->addAction(m_actNextFrame);
    tlMenu->addSeparator();
    tlMenu->addAction(m_actSplit);
    tlMenu->addAction(m_actDeleteClips);
    tlMenu->addAction(m_actRippleDelete);
    tlMenu->addSeparator();
    tlMenu->addAction(m_actSnap);
    tlMenu->addAction(m_actDetectBeats);
    {
        // Correct the beat grid of the music under the playhead.
        QMenu* grid = tlMenu->addMenu(tr("Beat &Grid"));
        auto add = [this, grid](const QString& text, BeatEdit e, int v = 0) {
            grid->addAction(text, this, [this, e, v] {
                if (!editBeatGrid(e, v))
                    statusBar()->showMessage(tr("Put the playhead on a music clip with beat markers (Detect Beats in Music first)."), 6000);
            });
        };
        QMenu* bar = grid->addMenu(tr("Beats per Bar"));
        for (int n : {2, 3, 4, 6})
            bar->addAction(tr("%1 beats (%2)").arg(n).arg(n == 3 ? tr("waltz, 3/4") : n == 6 ? tr("6/8") : n == 2 ? tr("march, 2/4") : tr("most music, 4/4")),
                           this, [this, n] { editBeatGrid(BeatEdit::BeatsPerBar, n); });
        add(tr("Start a Bar at the Playhead"), BeatEdit::BarStartHere);
        add(tr("Move Nearest Beat to the Playhead (shift all)"), BeatEdit::MoveBeatHere);
        add(tr("Add a Beat at the Playhead"), BeatEdit::AddBeat);
        add(tr("Remove the Beat at the Playhead"), BeatEdit::RemoveBeat);
        grid->addSeparator();
        add(tr("Detect Beats Again (discard corrections)"), BeatEdit::DetectAgain);
    }
    tlMenu->addSeparator();
    tlMenu->addAction(m_actNormalize);
    tlMenu->addAction(m_actDuck);
    tlMenu->addAction(m_actZoomIn);
    tlMenu->addAction(m_actZoomOut);
    tlMenu->addAction(m_actZoomFit);
    m_timelineMenu = tlMenu;

    QMenu* layerMenu = menuBar()->addMenu(tr("&Layer"));
    layerMenu->addAction(m_actAddText);
    QMenu* shapes = layerMenu->addMenu(tr("Add Shape"));
    shapes->addAction(m_actAddRect);
    shapes->addAction(m_actAddEllipse);
    shapes->addAction(m_actAddStar);
    shapes->addAction(m_actAddPolygon);
    layerMenu->addAction(m_actAddSolid);
    m_particleMenu = layerMenu->addMenu(tr("Add Particles"));
    for (const ParticlePreset& pp : particlePresets()) {
        QAction* a = m_particleMenu->addAction(pp.name, this, [this, id = pp.id] {
            if (m_project)
                addLayer(ClipKind::Particles,
                         particlePreset(id, m_project->settings().width, m_project->settings().height).toJson());
        });
        a->setToolTip(pp.description);
    }
    m_particleMenu->setToolTipsVisible(true);
    layerMenu->addSeparator();
    layerMenu->addAction(m_actAddAdjustment);
    layerMenu->addAction(m_actAddCamera);

    m_toolsMenu = menuBar()->addMenu(tr("T&ools"));
    m_toolsMenu->addAction(tr("Split at Scene Changes"), this, [this] {
        const int n = splitAtSceneChanges(m_timelinePanel->timeline()->selectedClips());
        statusBar()->showMessage(n > 0 ? tr("Cut into shots: %n cut(s) at scene changes (one undo step).", nullptr, n)
                                       : tr("Select a video clip first, or no scene changes were found."), 6000);
    });
    m_toolsMenu->addSeparator();
    m_toolsMenu->addAction(tr("Generate Subtitles (AI)…"), this, [this] {
        if (!m_project)
            return;
        if (!ai().available()) {
            info(tr("Generate Subtitles"), ai().status());
            return;
        }
        const QStringList sel = m_timelinePanel->timeline()->selectedClips();
        SubtitleDialog dlg(m_settings, !sel.isEmpty(), this);
        enableDarkTitleBar(&dlg);
        if (dlg.hasModel())
            warmUpAi(QStringLiteral("subtitles"), dlg.modelPath());
        if (dlg.exec() != QDialog::Accepted || !dlg.hasModel()) {
            releaseAiModels();
            return;
        }
        const int n = generateSubtitles(dlg.modelPath(), dlg.language(), dlg.selectedClipsOnly() ? sel : QStringList{});
        if (n >= 0)
            statusBar()->showMessage(tr("%n subtitle line(s) added on the \"Subtitles\" track.", nullptr, n), 8000);
    });
    m_toolsMenu->addAction(tr("Translate Subtitles (AI)…"), this, [this] {
        if (!m_project)
            return;
        if (!ai().supportsTranslation()) {
            info(tr("Translate Subtitles"), ai().available() ? tr("The AI plugin is too old for translation. Please update it.")
                                                             : ai().status());
            return;
        }
        const QString model = configuredModel(m_settings, QStringLiteral("translate"));
        if (model.isEmpty()) {
            info(tr("Translate Subtitles"), tr("No translation model is set up. Open Tools → AI Model Manager."));
            return;
        }
        QString sample;
        for (const Track& t : m_project->timeline()->tracks())
            for (const Clip& c : t.clips)
                if (c.kind == ClipKind::Text && c.content.value(kSubtitleKey).toBool() && sample.size() < 400)
                    sample += TextStyle::fromJson(c.content).text + QLatin1Char(' ');
        if (sample.isEmpty()) {
            info(tr("Translate Subtitles"), tr("There are no subtitles yet. Use Generate Subtitles or Import Subtitles first."));
            return;
        }
        const QString dir = QFileInfo(model).absolutePath();
        TranslateDialog dlg(ai().translationLanguages(dir), sample, this);
        enableDarkTitleBar(&dlg);
        warmUpAi(QStringLiteral("translate"), model);
        if (dlg.exec() != QDialog::Accepted) {
            releaseAiModels();
            return;
        }
        const int n = translateSubtitles(dir, dlg.from(), dlg.to(), dlg.hideOriginal());
        if (n >= 0)
            statusBar()->showMessage(tr("%n subtitle line(s) translated.", nullptr, n), 8000);
    });
    m_toolsMenu->addAction(tr("Translation Glossary…"), this, [this] {
        Glossary g;
        g.load(translationFile(QStringLiteral("glossary.json")));
        TranslationMemory mem;
        mem.load(translationFile(QStringLiteral("memory.json")));
        GlossaryDialog dlg(g, mem.size(), this);
        enableDarkTitleBar(&dlg);
        if (dlg.exec() == QDialog::Accepted) {
            g = dlg.glossary();
            if (!g.save(translationFile(QStringLiteral("glossary.json"))))
                warn(tr("Translation Glossary"), tr("The glossary could not be saved."));
        }
    });
    m_toolsMenu->addAction(tr("Sinhala Voice-over (AI)…"), this, [this] {
        if (!m_project)
            return;
        if (!ai().supportsSpeech()) {
            info(tr("Voice-over"), ai().available() ? tr("The AI plugin is too old for voice-overs. Please update it.")
                                                    : ai().status());
            return;
        }
        // Selected text layers give the starting text.
        QStringList texts;
        for (const QString& id : m_timelinePanel->timeline()->selectedClips())
            if (const Clip* c = m_project->timeline()->findClip(id); c && c->kind == ClipKind::Text)
                texts << TextStyle::fromJson(c->content).text;
        VoiceOverDialog dlg(m_settings, texts.join(QLatin1Char('\n')), this);
        enableDarkTitleBar(&dlg);
        if (dlg.hasVoice())
            warmUpAi(QStringLiteral("voice"), QDir(dlg.voiceDir()).filePath(QStringLiteral("model.onnx")));
        if (dlg.exec() != QDialog::Accepted || !dlg.hasVoice()) {
            releaseAiModels();
            return;
        }
        if (!addVoiceOver(dlg.voiceDir(), dlg.text(), dlg.speed(), m_engine->position(), dlg.addSubtitles()).isEmpty())
            statusBar()->showMessage(tr("Voice-over added on a new audio track."), 6000);
    });
    m_toolsMenu->addAction(tr("Import Subtitles (.srt)…"), this, [this] {
        if (!m_project)
            return;
        const QString f = QFileDialog::getOpenFileName(this, tr("Import Subtitles"), QString(), tr("SubRip subtitles (*.srt)"));
        if (!f.isEmpty())
            statusBar()->showMessage(tr("%n subtitle line(s) imported.", nullptr, importSubtitles(f)), 6000);
    });
    m_toolsMenu->addAction(tr("Export Subtitles (.srt)…"), this, [this] {
        if (!m_project)
            return;
        const QString f = QFileDialog::getSaveFileName(this, tr("Export Subtitles"),
                                                       QDir(m_settings.folder(Folder::Renders)).filePath(m_project->settings().name + QStringLiteral(".srt")),
                                                       tr("SubRip subtitles (*.srt)"));
        if (!f.isEmpty() && !exportSubtitles(f))
            warn(tr("Export Subtitles"), tr("There are no subtitles on the timeline (or the file could not be written)."));
    });
    m_toolsMenu->addAction(tr("Remove Background (AI)"), this, [this] {
        if (!m_project)
            return;
        if (!ai().available()) {
            info(tr("Remove Background"), ai().status());
            return;
        }
        const QString model = configuredModel(m_settings, QStringLiteral("matte"));
        if (model.isEmpty()) {
            info(tr("Remove Background"), tr("No background-removal model is set up. Open Tools → AI Model Manager."));
            return;
        }
        // A video clip selected on the timeline: cut out the whole clip (background job).
        const QStringList sel = m_timelinePanel->timeline()->selectedClips();
        if (sel.size() == 1) {
            const Clip* c = m_project->timeline()->findClip(sel.first());
            const MediaItem* m = c ? m_project->findMedia(c->mediaId) : nullptr;
            if (c && m && m->type == MediaType::Video && c->kind == ClipKind::Media) {
                if (videoMatteRunning()) {
                    info(tr("Remove Background"), tr("A video is already being processed. Wait for it or cancel it first."));
                    return;
                }
                // People: the fast people model; anything else: U²-Net small
                // (fast, softer edges) or U²-Net (best edges, slow).
                const QString peopleModel = configuredModel(m_settings, QStringLiteral("people"));
                QString smallModel = m_settings.aiModelPath(QStringLiteral("u2netp"));
                if (!QFileInfo(smallModel).isFile())
                    smallModel.clear();
                const QString bigModel = m_settings.aiModelPath(QStringLiteral("u2net"));
                QString use = QFileInfo(bigModel).isFile() ? bigModel : model;
                bool people = false;
                if (!peopleModel.isEmpty() || !smallModel.isEmpty()) {
                    QMessageBox box(QMessageBox::Question, tr("Remove Background"),
                                    tr("What should stay in the video?"), QMessageBox::Cancel, this);
                    QPushButton* p = peopleModel.isEmpty() ? nullptr : box.addButton(tr("People (fast)"), QMessageBox::AcceptRole);
                    QPushButton* fastAny = smallModel.isEmpty() ? nullptr
                                                                : box.addButton(tr("Anything (fast)"), QMessageBox::AcceptRole);
                    box.addButton(tr("Anything (best edges, slow)"), QMessageBox::AcceptRole);
                    enableDarkTitleBar(&box);
                    box.exec();
                    if (box.clickedButton() == box.button(QMessageBox::Cancel))
                        return;
                    people = p && box.clickedButton() == p;
                    if (people)
                        use = peopleModel;
                    else if (fastAny && box.clickedButton() == fastAny)
                        use = smallModel;
                }
                removeVideoBackground(sel.first(), use, people);
                return;
            }
        }
        const int n = removeBackgrounds(m_library->selectedIds(), model);
        statusBar()->showMessage(n > 0 ? tr("%n cut-out(s) added to the Media Library (transparent PNG).", nullptr, n)
                                       : tr("Select a video clip on the timeline, or photos in the Media Library."), 6000);
    });
    m_toolsMenu->addSeparator();
    m_toolsMenu->addAction(tr("AI Model Manager…"), this, [this] {
        ModelManagerDialog dlg(m_settings, ai(), this);
        enableDarkTitleBar(&dlg);
        dlg.exec();
    });

    m_windowMenu = menuBar()->addMenu(tr("&Window"));
    m_windowMenu->addAction(m_libraryDock->toggleViewAction());
    m_windowMenu->addAction(m_inspectorDock->toggleViewAction());
    m_windowMenu->addAction(m_timelineDock->toggleViewAction());
    m_windowMenu->addAction(m_animDock->toggleViewAction());
    m_windowMenu->addAction(m_effectsDock->toggleViewAction());
    m_windowMenu->addAction(m_queueDock->toggleViewAction());
    m_windowMenu->addSeparator();
    m_workspaceMenu = m_windowMenu->addMenu(tr("&Workspaces"));
    connect(m_workspaceMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildWorkspaceMenu);

    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("Open Data Folder"), this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(AppPaths::dataRoot()));
    });
    help->addAction(tr("Open Log File Folder"), this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(log::currentLogFile()).absolutePath()));
    });
    help->addSeparator();
    help->addAction(tr("User Guide"), this, [this] { showDocument(tr("User Guide"), QStringLiteral(":/about/user-guide.md")); },
                    QKeySequence::HelpContents);
    help->addAction(tr("Licenses and Credits"), this, &MainWindow::onLicenses);
    help->addAction(tr("About MotionForge Studio"), this, &MainWindow::onAbout);
}

void MainWindow::createStatusBar()
{
    m_autosaveLabel = new QLabel(this);
    m_autosaveLabel->setStyleSheet(QStringLiteral("color:#7c7f86; padding:0 8px;"));
    m_progress = new QProgressBar(this);
    m_progress->setFixedWidth(180);
    m_progress->setFormat(tr("Importing %v / %m"));
    m_progress->hide();
    m_cancelImport = new QToolButton(this);
    m_cancelImport->setText(tr("Cancel"));
    m_cancelImport->hide();
    connect(m_cancelImport, &QToolButton::clicked, m_importer, &MediaImporter::cancel);
    m_renderLabel = new QLabel(this);
    m_renderLabel->setStyleSheet(QStringLiteral("color:#8fb8ff; padding:0 8px;"));
    m_renderLabel->hide();
    statusBar()->addPermanentWidget(m_renderLabel);
    statusBar()->addPermanentWidget(m_progress);
    statusBar()->addPermanentWidget(m_cancelImport);
    statusBar()->addPermanentWidget(m_autosaveLabel);
}

void MainWindow::applySettings()
{
    m_autosave->setIntervalSeconds(m_settings.autosaveIntervalSec());
    m_autosave->setKeep(m_settings.autosaveKeep());
    m_autosave->setAutosaveRoot(m_settings.folder(Folder::Autosave));
    m_importer->setThreadCount(m_settings.importThreads());
    m_engine->setCacheLimit(m_settings.memoryCacheBytes());
    const double scale = m_settings.profile() == PerformanceProfile::Performance ? 0.25
                         : m_settings.profile() == PerformanceProfile::Quality   ? 1.0
                                                                                 : 0.5;
    m_engine->setPreviewScale(scale);
    m_renderQueue->setBenchmark(m_settings.encoderBenchmark());
    m_monitor->setPreviewScale(scale);
}

// ============================================================ timeline glue
void MainWindow::rebuildRenderContext()
{
    if (!m_project) {
        m_engine->setContext(nullptr);
        m_monitor->setTimelineEmpty(true);
        return;
    }
    ProxyManager* proxies = m_proxies;
    m_engine->setContext(buildRenderContext(
        *m_project, [proxies](const MediaItem& m) { return proxies->hasProxy(m) ? proxies->proxyPathFor(m) : QString(); },
        m_monitor->useProxies()));
    m_monitor->setTimelineEmpty(m_project->timeline()->duration() == 0);
    m_monitor->view()->setCanvasSize(QSize(m_project->settings().width, m_project->settings().height));
    updateGizmo();
}

// ============================================================== layers
void MainWindow::addLayer(ClipKind kind, const QJsonObject& content)
{
    if (!m_project)
        return;
    const QString id = timeline_ops::addGenerated(*m_project, kind, content, m_engine->position(), 5 * kFlicksPerSecond);
    if (id.isEmpty())
        return;
    m_timelinePanel->timeline()->selectClips({id});
    m_monitorTabs->setCurrentWidget(m_monitor);
    statusBar()->showMessage(tr("%1 added. Edit it in the Inspector; drag it in the Program monitor.")
                                 .arg(clipKindName(kind)), 6000);
}

void MainWindow::applyEffectTo(const QString& clipId, const QString& kind, const QString& id, bool nearEnd)
{
    if (!m_project)
        return;
    QString trackId;
    const Clip* c = m_project->timeline()->findClip(clipId, &trackId);
    if (!c || m_project->timeline()->track(trackId)->type != TrackType::Video) {
        statusBar()->showMessage(tr("Effects and transitions apply to video-track clips."), 4000);
        return;
    }
    if (kind == QLatin1String("fx")) {
        if (c->kind == ClipKind::Camera)
            return;
        layer_ops::addEffect(*m_project, clipId, id);
        if (const EffectDef* d = findEffect(id))
            statusBar()->showMessage(tr("%1 added. Adjust it in the Inspector.").arg(d->name), 5000);
    } else {
        TransitionRef t;
        t.type = id;
        t.duration = std::min<Flicks>(kFlicksPerSecond * 3 / 4, c->duration / 2);
        t.direction = 1;
        layer_ops::setTransition(*m_project, clipId, !nearEnd, t);
        if (const TransitionDef* d = findTransition(id))
            statusBar()->showMessage(tr("%1 set as %2 transition.").arg(d->name, nearEnd ? tr("Out") : tr("In")), 5000);
    }
    m_timelinePanel->timeline()->selectClips({clipId});
    m_inspectorStack->setCurrentWidget(m_clipInspector);
}

void MainWindow::onTimelineSelectionChanged()
{
    const QStringList sel = m_timelinePanel->timeline()->selectedClips();
    const QString id = sel.size() == 1 ? sel.first() : QString();
    m_clipInspector->setClip(m_project.get(), id);
    m_clipInspector->setTime(m_engine->position());
    m_keyframes->setClip(m_project.get(), id);
    m_effectsPanel->setApplyEnabled(!sel.isEmpty());
    if (!id.isEmpty())
        m_inspectorStack->setCurrentWidget(m_clipInspector);
    updateGizmo();
}

void MainWindow::updateGizmo()
{
    FrameView* view = m_monitor->view();
    FrameView::Selection sel;
    const QStringList ids = m_timelinePanel->timeline()->selectedClips();
    const RenderContextPtr ctx = m_engine->context();
    if (m_project && ctx && ids.size() == 1 && !m_engine->isPlaying()) {
        for (const LayerState& L : evaluateLayers(*ctx, m_engine->position()))
            if (L.clip->id == ids.first()) {
                sel.valid = true;
                sel.world = L.world;
                sel.rect = L.visible;
                sel.anchor = L.world.map(QPointF(L.clip->value(prop::AnchorX, m_engine->position()),
                                                 L.clip->value(prop::AnchorY, m_engine->position())));
            }
    }
    view->setSelection(sel);
    // Motion path / path mask handles of the selected layer.
    FrameView::EditOverlay overlay;
    if (sel.valid) {
        path_edit::LayerSpace space;
        const Clip* c = m_project->timeline()->findClip(ids.first());
        if (c && path_edit::layerSpace(*ctx, ids.first(), m_engine->position(), space))
            overlay = path_edit::buildOverlay(*c, space, m_engine->position());
    }
    view->setEditOverlay(overlay);
    if (!m_pen.clipId.isEmpty() && (ids.size() != 1 || ids.first() != m_pen.clipId))
        finishPenMask(); // selection moved away from the layer being drawn on
}

void MainWindow::onHandleDragged(int id, QPointF canvasPos, bool finished, bool alt)
{
    const QStringList ids = m_timelinePanel->timeline()->selectedClips();
    const RenderContextPtr ctx = m_engine->context();
    if (!m_project || !ctx || ids.size() != 1)
        return;
    if (m_pathDrag != id) {
        m_pathDrag = id;
        ++m_pathDragSerial;
        m_project->undoStack()->breakMerge();
    }
    path_edit::LayerSpace space;
    if (path_edit::layerSpace(*ctx, ids.first(), m_engine->position(), space))
        path_edit::dragHandle(*m_project, space, ids.first(), m_engine->position(), id, canvasPos, alt,
                              QStringLiteral("path-drag-%1").arg(m_pathDragSerial));
    if (finished) {
        m_pathDrag = -1;
        m_project->undoStack()->breakMerge();
    }
    updateGizmo();
}

void MainWindow::startPenMask(const QString& clipId)
{
    if (!m_project || clipId.isEmpty())
        return;
    finishPenMask();
    m_engine->pause();
    m_pen = {};
    m_pen.clipId = clipId;
    m_monitorTabs->setCurrentWidget(m_monitor);
    m_monitor->view()->setPenMode(true);
    statusBar()->showMessage(tr("Pen: click to add points, drag for curves. Click the first point or press Enter to finish."));
}

void MainWindow::finishPenMask()
{
    if (m_pen.clipId.isEmpty())
        return;
    const bool drew = !m_pen.maskUid.isEmpty();
    const bool kept = m_project && path_edit::penFinish(*m_project, m_pen);
    m_pen = {};
    m_monitor->view()->setPenMode(false);
    statusBar()->showMessage(kept ? tr("Path mask added. Drag its points on the monitor to adjust.")
                             : drew ? tr("A path mask needs at least 3 points: removed.")
                                    : QString(),
                             4000);
    updateGizmo();
}

void MainWindow::onLayerPicked(QPointF canvasPos)
{
    const RenderContextPtr ctx = m_engine->context();
    if (!m_project || !ctx || m_engine->isPlaying())
        return;
    const QVector<LayerState> layers = evaluateLayers(*ctx, m_engine->position());
    for (auto it = layers.crbegin(); it != layers.crend(); ++it) { // topmost first
        bool ok = false;
        const QTransform inv = it->world.inverted(&ok);
        if (ok && it->visible.contains(inv.map(canvasPos))) {
            m_timelinePanel->timeline()->selectClips({it->clip->id});
            return;
        }
    }
    m_timelinePanel->timeline()->clearSelection();
}

void MainWindow::onTransformDrag(int mode, QPointF start, QPointF current, bool finished)
{
    const QStringList ids = m_timelinePanel->timeline()->selectedClips();
    if (!m_project || ids.size() != 1)
        return;
    const QString id = ids.first();
    const Clip* c = m_project->timeline()->findClip(id);
    const Flicks t = m_engine->position();
    if (!c)
        return;
    if (m_gizmo.clipId != id || m_gizmo.finished) {
        // Drag starts: remember the values we start from.
        m_gizmo = {};
        m_gizmo.clipId = id;
        m_gizmo.finished = false; // this drag is now in progress
        const QPointF pos = layerPosition(*c, t); // where the layer really is (motion path)
        m_gizmo.posX = pos.x();
        m_gizmo.posY = pos.y();
        m_gizmo.scaleX = c->value(prop::ScaleX, t);
        m_gizmo.scaleY = c->value(prop::ScaleY, t);
        m_gizmo.rotation = c->value(prop::Rotation, t);
        for (const LayerState& L : evaluateLayers(*m_engine->context(), t))
            if (L.clip->id == id) {
                // Parent space = world without the layer's own transform.
                const QTransform parentWorld = localTransform(*L.clip, t).inverted() * L.world;
                m_gizmo.parentInv = parentWorld.inverted();
                m_gizmo.anchor = L.world.map(QPointF(L.clip->value(prop::AnchorX, t), L.clip->value(prop::AnchorY, t)));
            }
        m_project->undoStack()->breakMerge();
    }
    QMap<QString, double> values;
    switch (FrameView::DragMode(mode)) {
    case FrameView::DragMode::Move: {
        // Canvas delta expressed in the parent's coordinate space.
        const QPointF d = m_gizmo.parentInv.map(current) - m_gizmo.parentInv.map(start);
        values[prop::PosX] = std::round(m_gizmo.posX + d.x());
        values[prop::PosY] = std::round(m_gizmo.posY + d.y());
        break;
    }
    case FrameView::DragMode::Scale: {
        const double d0 = QLineF(m_gizmo.anchor, start).length();
        const double d1 = QLineF(m_gizmo.anchor, current).length();
        if (d0 > 1.0) {
            const double f = d1 / d0;
            values[prop::ScaleX] = std::round(m_gizmo.scaleX * f * 10) / 10;
            values[prop::ScaleY] = std::round(m_gizmo.scaleY * f * 10) / 10;
        }
        break;
    }
    case FrameView::DragMode::Rotate: {
        // Accumulate small wrapped steps so a drag can go round several turns.
        if (m_gizmo.lastAngle > 1e8)
            m_gizmo.lastAngle = QLineF(m_gizmo.anchor, start).angle();
        const double a = QLineF(m_gizmo.anchor, current).angle();
        double step = -(a - m_gizmo.lastAngle); // QLineF angles are counter-clockwise
        while (step > 180.0)
            step -= 360.0;
        while (step <= -180.0)
            step += 360.0;
        m_gizmo.turned += step;
        m_gizmo.lastAngle = a;
        double delta = m_gizmo.turned;
        if (QApplication::keyboardModifiers() & Qt::ShiftModifier)
            delta = std::round(delta / 15.0) * 15.0; // Shift snaps to 15 degrees
        values[prop::Rotation] = std::round((m_gizmo.rotation + delta) * 10) / 10;
        break;
    }
    }
    if (!values.isEmpty())
        timeline_ops::setProperties(*m_project, id, values, t, QStringLiteral("gizmo/") + id);
    if (finished) {
        m_gizmo.finished = true;
        m_project->undoStack()->breakMerge();
    }
    // Show the result immediately (the render context rebuild follows).
    m_contextTimer.stop();
    rebuildRenderContext();
}

void MainWindow::splitAtPlayhead()
{
    if (!m_project)
        return;
    QStringList ids = m_timelinePanel->timeline()->selectedClips();
    const Flicks at = m_engine->position();
    if (ids.isEmpty()) {
        // Nothing selected: split every clip under the playhead.
        for (const Track& t : m_project->timeline()->tracks())
            for (const Clip& c : t.clips)
                if (at > c.start && at < c.end())
                    ids << c.id;
    }
    if (!timeline_ops::splitAt(*m_project, ids, at))
        statusBar()->showMessage(tr("Nothing to split at the playhead."), 3000);
}

void MainWindow::appendToTimeline(const QStringList& mediaIds)
{
    if (!m_project)
        return;
    const Timeline* tl = m_project->timeline();
    const QString v = tl->trackIds(TrackType::Video).value(0);
    const QString a = tl->trackIds(TrackType::Audio).value(0);
    QStringList created;
    for (const QString& id : mediaIds) {
        Flicks end = 0;
        for (const QString& trackId : {v, a})
            if (const Track* t = tl->track(trackId); t && !t->clips.isEmpty())
                end = std::max(end, t->clips.last().end());
        created << timeline_ops::addMedia(*m_project, id, v, a, end, 5 * kFlicksPerSecond);
    }
    if (!created.isEmpty()) {
        m_timelinePanel->timeline()->selectClips(created);
        m_monitorTabs->setCurrentWidget(m_monitor);
    }
}

// ======================================================= project lifecycle
void MainWindow::setProject(std::unique_ptr<Project> project)
{
    m_importer->cancel();
    m_engine->pause();
    m_beats.clear();
    m_autosave->setProject(nullptr);
    m_library->setProject(nullptr);
    m_inspector->setProject(nullptr);
    m_timelinePanel->setProject(nullptr);
    m_clipInspector->setClip(nullptr, {});
    m_keyframes->setClip(nullptr, {});
    m_monitor->view()->setSelection({});
    m_monitor->view()->setEditOverlay({});
    m_monitor->view()->setPenMode(false);
    m_pen = {};
    m_inspectorStack->setCurrentWidget(m_inspector);
    m_viewer->showMedia(nullptr);
    if (m_changeDock)
        m_changeDock->hide(); // "Change it" belongs to the project of the last Auto Edit
    m_project = std::move(project);
    m_contextTimer.stop();
    m_engine->seek(0);

    if (m_project) {
        Project* p = m_project.get();
        connect(p, &Project::modifiedChanged, this, &MainWindow::updateTitle);
        connect(p, &Project::filePathChanged, this, &MainWindow::updateTitle);
        connect(p->undoStack(), &UndoStack::changed, this, &MainWindow::updateActions);
        m_library->setProject(p);
        m_inspector->setProject(p);
        m_autosave->setProject(p);
        m_timelinePanel->setProject(p);
        m_clipInspector->setClip(p, {});
        m_keyframes->setClip(p, {});
        connect(p->timeline(), &Timeline::changed, &m_contextTimer, qOverload<>(&QTimer::start));
        connect(p, &Project::mediaInserted, &m_contextTimer, qOverload<>(&QTimer::start));
        connect(p, &Project::mediaRemoved, &m_contextTimer, qOverload<>(&QTimer::start));
        connect(p, &Project::mediaChanged, &m_contextTimer, qOverload<>(&QTimer::start));
        connect(p, &Project::settingsChanged, &m_contextTimer, qOverload<>(&QTimer::start));
        showWorkspace();
        if (!p->workspaceState().isEmpty()) {
            restoreState(p->workspaceState());
            ensureDocks(p->workspaceState());
        }
    } else {
        showHome();
    }
    m_autosaveLabel->clear();
    rebuildRenderContext();
    m_engine->seek(0);
    updateTitle();
    updateActions();
    updateSession();
}

bool MainWindow::newProject(const ProjectSettings& settings, const QString& filePath)
{
    if (!closeProject())
        return false;
    auto p = std::make_unique<Project>();
    p->setSettings(settings);
    p->setFilePath(QDir::cleanPath(filePath));
    p->setWorkspaceState(m_workspaceVisible ? saveState() : m_workspaceLayout);
    setProject(std::move(p));
    if (!saveProject())
        return false;
    qInfo() << "Created project" << filePath;
    return true;
}

bool MainWindow::openProject(const QString& path)
{
    if (m_project && QFileInfo(m_project->filePath()) == QFileInfo(path)) {
        showWorkspace();
        return true;
    }
    if (!closeProject())
        return false;
    auto p = std::make_unique<Project>();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const LoadResult r = ProjectStore::load(*p, path);
    QApplication::restoreOverrideCursor();
    if (!r.ok) {
        warn(tr("Cannot Open Project"), tr("%1\n\n%2").arg(QDir::toNativeSeparators(path), r.error));
        if (!QFileInfo::exists(path))
            m_settings.removeRecentProject(path);
        m_home->refresh();
        return false;
    }
    setProject(std::move(p));
    m_settings.addRecentProject(m_project->filePath());
    qInfo() << "Opened project" << path << "media:" << m_project->mediaCount() << "missing:" << r.missingCount;
    if (r.missingCount > 0) {
        statusBar()->showMessage(tr("%1 media file(s) are missing. Right-click them to relink, or use "
                                    "Edit → Find Missing Media.").arg(r.missingCount), 15000);
    }
    if (r.relinkedFromRelative > 0)
        statusBar()->showMessage(tr("%1 moved media file(s) were found automatically next to the project.")
                                     .arg(r.relinkedFromRelative), 15000);
    return true;
}

bool MainWindow::recoverSession(const SessionInfo& session)
{
    if (!closeProject())
        return false;
    auto p = std::make_unique<Project>();
    const LoadResult r = ProjectStore::load(*p, session.autosavePath);
    if (!r.ok) {
        warn(tr("Recovery Failed"), r.error);
        return false;
    }
    // Continue as the original project, but unsaved so the user decides.
    p->setFilePath(r.originPath);
    p->markModified();
    setProject(std::move(p));
    SessionGuard::discard(session);
    statusBar()->showMessage(tr("Recovered from autosave. Save to keep the recovered version."), 15000);
    qInfo() << "Recovered session from" << session.autosavePath;
    return true;
}

bool MainWindow::saveProject()
{
    if (!m_project)
        return false;
    if (m_project->filePath().isEmpty()) {
        onSaveAs();
        return !m_project->isModified();
    }
    return saveProjectAs(m_project->filePath());
}

bool MainWindow::saveProjectAs(const QString& path)
{
    if (!m_project)
        return false;
    QString target = QDir::cleanPath(path);
    if (!target.endsWith(QStringLiteral(".mfproj"), Qt::CaseInsensitive))
        target += QStringLiteral(".mfproj");
    if (m_workspaceVisible)
        m_project->setWorkspaceState(saveState());

    SaveOptions opt;
    opt.backupDir = QDir(m_settings.folder(Folder::Backups)).filePath(m_project->id());
    opt.backupKeep = m_settings.backupKeep();
    QString error;
    // Written from a snapshot on a worker thread: the window keeps drawing
    // (big projects take about a second on a hard disk).
    std::unique_ptr<Project> snap = m_project->snapshotForSave();
    bool saved = false;
    runBusy(tr("Saving…"), 1, [&](std::atomic<int>& done, const std::atomic<bool>&) {
        saved = ProjectStore::save(*snap, target, opt, &error);
        done = 1;
    });
    snap.reset();
    if (!saved) {
        warn(tr("Save Failed"), tr("Could not save the project to\n%1\n\n%2").arg(QDir::toNativeSeparators(target), error));
        return false;
    }
    m_project->setFilePath(target);
    m_project->markSaved();
    m_settings.addRecentProject(target);
    statusBar()->showMessage(tr("Saved %1").arg(QDir::toNativeSeparators(target)), 4000);
    updateSession();
    return true;
}

bool MainWindow::closeProject()
{
    if (!m_project)
        return true;
    if (!maybeSave())
        return false;
    if (m_workspaceVisible)
        m_workspaceLayout = saveState();
    setProject(nullptr);
    m_home->refresh();
    return true;
}

bool MainWindow::maybeSave()
{
    if (!m_project || !m_project->isModified())
        return true;
    if (!m_interactive)
        return true; // tests: discard (autosave copy still exists)
    const auto answer = QMessageBox::question(
        this, tr("Unsaved Changes"),
        tr("Save changes to \"%1\" before closing?").arg(m_project->settings().name),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel)
        return false;
    if (answer == QMessageBox::Save)
        return saveProject();
    return true;
}

void MainWindow::checkCrashRecovery()
{
    const QVector<SessionInfo> crashed = m_session.findCrashedSessions();
    for (const SessionInfo& s : crashed) {
        const bool hasAutosave = !s.autosavePath.isEmpty() && QFileInfo::exists(s.autosavePath);
        if (!hasAutosave) {
            qInfo() << "Previous session ended unexpectedly without an autosave; project:" << s.projectPath;
            SessionGuard::discard(s);
            continue;
        }
        if (!m_interactive) {
            SessionGuard::discard(s);
            continue;
        }
        const QString name = s.projectName.isEmpty() ? tr("your project") : QStringLiteral("\"%1\"").arg(s.projectName);
        QMessageBox box(QMessageBox::Warning, tr("Recover Unsaved Work?"),
                        tr("MotionForge did not close properly last time.\n\n"
                           "An autosave of %1 from %2 is available.")
                            .arg(name, QLocale().toString(s.autosaveTime, QLocale::ShortFormat)),
                        QMessageBox::NoButton, this);
        QPushButton* recover = box.addButton(tr("Recover"), QMessageBox::AcceptRole);
        box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
        box.setDefaultButton(recover);
        box.exec();
        if (box.clickedButton() == recover) {
            recoverSession(s);
            break; // one project at a time
        }
        SessionGuard::discard(s);
    }
}

// ================================================================ media
void MainWindow::importFiles(const QStringList& paths)
{
    if (!m_project) {
        statusBar()->showMessage(tr("Create or open a project first, then import media."), 6000);
        return;
    }
    QSet<QString> existing;
    for (const MediaItem& m : m_project->media())
        existing.insert(mediaPathKey(m.path));
    m_progress->setValue(0);
    m_progress->show();
    m_cancelImport->show();
    m_importer->import(paths, existing);
}

void MainWindow::onImportFinished(const ImportBatchResult& result)
{
    if (!m_importer->isBusy()) {
        m_progress->hide();
        m_cancelImport->hide();
    }
    if (!m_project)
        return;
    if (!result.imported.isEmpty()) {
        // Another batch may have imported the same file meanwhile.
        QVector<MediaItem> fresh;
        for (const MediaItem& m : result.imported)
            if (!m_project->findMediaByPath(m.path))
                fresh.push_back(m);
        if (!fresh.isEmpty())
            m_project->undoStack()->push(std::make_unique<AddMediaCommand>(m_project.get(), fresh));
        // Background proxies for heavy footage (policy depends on the profile).
        const PerformanceProfile prof = m_settings.profile();
        for (const MediaItem& m : fresh)
            if (m.type == MediaType::Video &&
                (prof == PerformanceProfile::Performance ? m.info.height > 720
                                                         : prof == PerformanceProfile::Balanced && proxyRecommended(m)))
                m_proxies->request(m);
    }
    QString msg = result.canceled ? tr("Import canceled.") : tr("Imported %n file(s).", nullptr, int(result.imported.size()));
    if (!result.skipped.isEmpty())
        msg += tr(" Skipped %n.", nullptr, int(result.skipped.size()));
    statusBar()->showMessage(msg, 6000);
    qInfo() << msg;
    if (!result.failed.isEmpty()) {
        for (const QString& f : result.failed)
            qWarning() << "Import failed:" << f;
        warn(tr("Some Files Could Not Be Imported"), result.failed.mid(0, 15).join(QLatin1Char('\n')));
    }
}

void MainWindow::onCurrentMediaChanged(const QString& id)
{
    m_inspector->showMedia(id);
    if (!id.isEmpty())
        m_inspectorStack->setCurrentWidget(m_inspector);
    if (!id.isEmpty() && !m_engine->isPlaying())
        m_monitorTabs->setCurrentWidget(m_viewer);
    m_viewer->showMedia(m_project && !id.isEmpty() ? m_project->findMedia(id) : nullptr);
}

void MainWindow::onRemoveMedia(const QStringList& ids)
{
    if (!m_project || ids.isEmpty())
        return;
    m_project->undoStack()->push(std::make_unique<RemoveMediaCommand>(m_project.get(), ids));
}

void MainWindow::onRelinkMedia(const QString& id)
{
    if (!m_project)
        return;
    const MediaItem* old = m_project->findMedia(id);
    if (!old)
        return;
    const QString suffix = QFileInfo(old->path).suffix();
    const QString startDir = QFileInfo(old->path).absolutePath();
    const QString file = QFileDialog::getOpenFileName(
        this, tr("Locate \"%1\"").arg(old->displayName()), QFileInfo::exists(startDir) ? startDir : QString(),
        tr("Same type (*.%1);;All media (%2)").arg(suffix, supportedMediaFilters().join(QLatin1Char(' '))));
    if (file.isEmpty())
        return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const ImportOutcome o = MediaImporter::importOne(file, m_thumbs);
    QApplication::restoreOverrideCursor();
    if (!o.error.isEmpty()) {
        warn(tr("Cannot Use This File"), o.error);
        return;
    }
    MediaItem replacement = o.item;
    replacement.id = old->id; // keep identity so future timeline clips stay linked
    replacement.importedAt = old->importedAt;
    m_project->undoStack()->push(std::make_unique<RelinkMediaCommand>(m_project.get(), replacement));
    onCurrentMediaChanged(m_library->currentId());
}

int MainWindow::relinkFromFolder(const QString& folder)
{
    if (!m_project)
        return 0;
    QVector<MediaItem> missing;
    for (const MediaItem& m : m_project->media())
        if (m.missing)
            missing.push_back(m);
    if (missing.isEmpty())
        return 0;
    const QHash<QString, QString> found = findRelinkCandidates(missing, folder);
    auto macro = std::make_unique<MacroCommand>(tr("Relink %n Missing File(s)", nullptr, int(found.size())));
    for (auto it = found.cbegin(); it != found.cend(); ++it) {
        const MediaItem* old = m_project->findMedia(it.key());
        if (!old)
            continue;
        MediaItem m = *old;
        m.path = it.value();
        m.missing = false;
        const QFileInfo fi(m.path);
        m.fileModified = fi.lastModified().toUTC();
        m.fileSize = fi.size();
        macro->add(std::make_unique<RelinkMediaCommand>(m_project.get(), m));
    }
    const int n = macro->size();
    if (n > 0)
        m_project->undoStack()->push(std::move(macro));
    return n;
}

void MainWindow::onFindMissing()
{
    if (!m_project)
        return;
    const int missing = m_project->missingMediaCount();
    if (missing == 0) {
        info(tr("Find Missing Media"), tr("No media files are missing."));
        return;
    }
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Search for %n Missing File(s) In…", nullptr, missing));
    if (folder.isEmpty())
        return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const int n = relinkFromFolder(folder);
    QApplication::restoreOverrideCursor();
    info(tr("Find Missing Media"), tr("Relinked %1 of %2 missing file(s).").arg(n).arg(missing));
}

void MainWindow::onRevealMedia(const QString& id)
{
    const MediaItem* m = m_project ? m_project->findMedia(id) : nullptr;
    if (!m)
        return;
    QProcess::startDetached(QStringLiteral("explorer.exe"),
                            {QStringLiteral("/select,"), QDir::toNativeSeparators(m->path)});
}

// ============================================================== dialogs
void MainWindow::onNewProject()
{
    NewProjectDialog dlg(m_settings.folder(Folder::Projects), this);
    if (dlg.exec() != QDialog::Accepted)
        return;
    newProject(dlg.projectSettings(), dlg.filePath());
}

void MainWindow::onOpenProject()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Open Project"), m_settings.folder(Folder::Projects),
                                                      tr("MotionForge Projects (*.mfproj)"));
    if (!path.isEmpty())
        openProject(path);
}

void MainWindow::onSaveAs()
{
    if (!m_project)
        return;
    const QString start = m_project->filePath().isEmpty()
                              ? NewProjectDialog::uniqueFilePath(m_settings.folder(Folder::Projects), m_project->settings().name)
                              : m_project->filePath();
    const QString path = QFileDialog::getSaveFileName(this, tr("Save Project As"), start,
                                                      tr("MotionForge Projects (*.mfproj)"));
    if (!path.isEmpty())
        saveProjectAs(path);
}

void MainWindow::onImport()
{
    if (!m_project)
        return;
    const QString filter = tr("Media files (%1);;All files (*)").arg(supportedMediaFilters().join(QLatin1Char(' ')));
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Import Media"), QString(), filter);
    if (!files.isEmpty())
        importFiles(files);
}

void MainWindow::onSettings()
{
    SettingsDialog dlg(m_settings, m_thumbs, this);
    if (dlg.exec() == QDialog::Accepted)
        applySettings();
}

void MainWindow::onLicenses() { showDocument(tr("Licenses and Credits"), QStringLiteral(":/about/THIRD-PARTY-NOTICES.md")); }

void MainWindow::showDocument(const QString& title, const QString& resource)
{
    initAboutResources();
    QDialog dlg(this);
    dlg.setWindowTitle(title);
    dlg.resize(900, 700);
    auto* view = new QTextBrowser(&dlg);
    view->setOpenExternalLinks(false);
    QFile f(resource);
    if (f.open(QIODevice::ReadOnly))
        view->setMarkdown(QString::fromUtf8(f.readAll()));
    auto* close = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(close, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto* l = new QVBoxLayout(&dlg);
    l->addWidget(view);
    l->addWidget(close);
    enableDarkTitleBar(&dlg);
    dlg.exec();
}

void MainWindow::onAbout()
{
    QMessageBox::about(
        this, tr("About MotionForge Studio"),
        tr("<h3>MotionForge Studio %1</h3>"
           "<p>Offline motion graphics and automated video creation.<br>"
           "No cloud, no accounts, no telemetry.</p>"
           "<p><b>Open-source components</b></p>"
           "<ul>"
           "<li>Qt %2 — LGPL v3 (dynamically linked)</li>"
           "<li>FFmpeg — LGPL v3 (dynamically linked, no GPL components)</li>"
           "<li>SQLite — public domain · miniaudio — public domain / MIT-0</li>"
           "<li>Optional AI plugin: whisper.cpp, ONNX Runtime — MIT</li>"
           "</ul>"
           "<p>Full list and licenses: Help → Licenses and Credits.</p>"
           "<p>Data folder: %3</p>")
            .arg(QStringLiteral(MF_VERSION), QString::fromLatin1(qVersion()),
                 QDir::toNativeSeparators(AppPaths::dataRoot())));
}

// ============================================================ workspaces
void MainWindow::rebuildWorkspaceMenu()
{
    m_workspaceMenu->clear();
    const QStringList names = m_settings.workspaceNames();
    for (const QString& name : names) {
        m_workspaceMenu->addAction(name, this, [this, name] {
            restoreState(m_settings.workspace(name));
            ensureDocks(m_settings.workspace(name));
        })
            ->setEnabled(m_workspaceVisible);
    }
    if (!names.isEmpty())
        m_workspaceMenu->addSeparator();
    m_workspaceMenu->addAction(tr("Save Current Layout As…"), this, &MainWindow::onSaveWorkspaceAs)
        ->setEnabled(m_workspaceVisible);
    if (!names.isEmpty()) {
        QMenu* del = m_workspaceMenu->addMenu(tr("Delete Layout"));
        for (const QString& name : names)
            del->addAction(name, this, [this, name] { m_settings.removeWorkspace(name); });
    }
    m_workspaceMenu->addSeparator();
    m_workspaceMenu->addAction(tr("Reset to Default Layout"), this, [this] { applyDefaultLayout(); })
        ->setEnabled(m_workspaceVisible);
}

void MainWindow::onSaveWorkspaceAs()
{
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Save Layout"), tr("Layout name:"), QLineEdit::Normal,
                                               tr("My Layout"), &ok).trimmed();
    if (ok && !name.isEmpty())
        m_settings.saveWorkspace(name, saveState());
}

void MainWindow::rebuildRecentMenu()
{
    m_recentMenu->clear();
    const QStringList recent = m_settings.recentProjects();
    for (const QString& path : recent)
        m_recentMenu->addAction(QDir::toNativeSeparators(path), this, [this, path] { openProject(path); });
    if (recent.isEmpty())
        m_recentMenu->addAction(tr("(none)"))->setEnabled(false);
}

// ================================================================= view
void MainWindow::showHome()
{
    if (m_workspaceVisible)
        m_workspaceLayout = saveState();
    m_workspaceVisible = false;
    for (QDockWidget* d : {m_libraryDock, m_inspectorDock, m_timelineDock, m_animDock, m_effectsDock})
        d->hide();
    m_central->setCurrentWidget(m_home);
    m_home->refresh();
}

void MainWindow::showWorkspace()
{
    m_central->setCurrentWidget(m_monitorTabs);
    if (!m_workspaceVisible) {
        m_workspaceVisible = true;
        if (m_workspaceLayout.isEmpty() || !restoreState(m_workspaceLayout))
            applyDefaultLayout();
        // A layout saved while docks were hidden would keep them hidden.
        if (m_libraryDock->isHidden() && m_inspectorDock->isHidden()) {
            m_libraryDock->show();
            m_inspectorDock->show();
        }
        ensureDocks(m_workspaceLayout);
        // Layouts saved before the timeline existed (Phase 2) lack its dock.
        if (m_timelineDock->isHidden() || dockWidgetArea(m_timelineDock) == Qt::NoDockWidgetArea) {
            addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
            m_timelineDock->show();
            resizeDocks({m_timelineDock}, {std::max(height(), 700) * 38 / 100}, Qt::Vertical);
        }
    }
}

bool layoutHasDock(const QByteArray& state, const QString& objectName)
{
    // Dock names are stored as UTF-16 (big-endian) strings by QDataStream.
    QByteArray utf16;
    for (const QChar c : objectName) {
        utf16.append(char(c.unicode() >> 8));
        utf16.append(char(c.unicode() & 0xFF));
    }
    return state.contains(utf16);
}

void MainWindow::ensureDocks(const QByteArray& restoredState)
{
    // Panels added in later versions are missing from older saved layouts
    // (in settings or inside project files): place them sensibly.
    if (!tabifiedDockWidgets(m_libraryDock).contains(m_effectsDock)) {
        tabifyDockWidget(m_libraryDock, m_effectsDock); // share space with the Media Library
        m_effectsDock->show();
        m_libraryDock->raise();
    }
    if (m_animDock->isHidden() || dockWidgetArea(m_animDock) == Qt::NoDockWidgetArea) {
        splitDockWidget(m_timelineDock, m_animDock, Qt::Horizontal);
        m_animDock->show();
    }
    if (!restoredState.isEmpty() && !layoutHasDock(restoredState, m_queueDock->objectName())) {
        tabifyDockWidget(m_animDock, m_queueDock); // added in v0.7
        m_queueDock->show();
        m_animDock->raise();
    }
}

void MainWindow::applyDefaultLayout()
{
    // Built from the live window size (a saved state captured before the
    // window was shown would carry wrong panel sizes).
    for (QDockWidget* d : {m_libraryDock, m_inspectorDock}) {
        d->setFloating(false);
        d->show();
    }
    m_timelineDock->setFloating(false);
    m_timelineDock->show();
    addDockWidget(Qt::BottomDockWidgetArea, m_timelineDock);
    addDockWidget(Qt::LeftDockWidgetArea, m_libraryDock);
    m_effectsDock->setFloating(false);
    m_effectsDock->show();
    tabifyDockWidget(m_libraryDock, m_effectsDock);
    m_libraryDock->raise();
    addDockWidget(Qt::RightDockWidgetArea, m_inspectorDock);
    const int w = std::max(width(), 1024);
    const int h = std::max(height(), 700);
    resizeDocks({m_libraryDock, m_inspectorDock}, {w * 24 / 100, w * 20 / 100}, Qt::Horizontal);
    resizeDocks({m_timelineDock}, {h * 38 / 100}, Qt::Vertical);
    m_animDock->setFloating(false);
    m_animDock->show();
    splitDockWidget(m_timelineDock, m_animDock, Qt::Horizontal);
    resizeDocks({m_timelineDock, m_animDock}, {w * 64 / 100, w * 36 / 100}, Qt::Horizontal);
    m_queueDock->setFloating(false);
    m_queueDock->show();
    tabifyDockWidget(m_animDock, m_queueDock);
    m_animDock->raise();
}

void MainWindow::updateTitle()
{
    QString title = QStringLiteral("MotionForge Studio");
    if (m_project) {
        title = QStringLiteral("%1%2 — MotionForge Studio")
                    .arg(m_project->settings().name, m_project->isModified() ? QStringLiteral(" •") : QString());
    }
    setWindowTitle(title);
}

void MainWindow::updateActions()
{
    const bool has = m_project != nullptr;
    m_actSave->setEnabled(has);
    m_actSaveTemplate->setEnabled(has && m_project->timeline()->duration() > 0);
    m_actSaveAs->setEnabled(has);
    m_actImport->setEnabled(has);
    m_actClose->setEnabled(has);
    m_actRemove->setEnabled(has);
    m_actFindMissing->setEnabled(has);
    for (QAction* a : {m_actPlay, m_actSplit, m_actDeleteClips, m_actRippleDelete, m_actPrevFrame, m_actNextFrame,
                       m_actHome, m_actEnd, m_actSnap, m_actZoomIn, m_actZoomOut, m_actZoomFit, m_actAddText, m_actAddRect,
                       m_actAddEllipse, m_actAddStar, m_actAddPolygon, m_actAddSolid, m_actAddAdjustment,
                       m_actAddCamera, m_actDetectBeats, m_actExport, m_actNormalize, m_actDuck})
        a->setEnabled(has);
    if (m_particleMenu)
        m_particleMenu->setEnabled(has);
    UndoStack* s = has ? m_project->undoStack() : nullptr;
    m_actUndo->setEnabled(s && s->canUndo());
    m_actRedo->setEnabled(s && s->canRedo());
    m_actUndo->setText(s && s->canUndo() ? tr("&Undo %1").arg(s->undoText()) : tr("&Undo"));
    m_actRedo->setText(s && s->canRedo() ? tr("&Redo %1").arg(s->redoText()) : tr("&Redo"));
}

void MainWindow::updateSession()
{
    if (!m_project) {
        m_session.update({}, {}, {});
        return;
    }
    m_session.update(m_project->filePath(), m_project->settings().name, m_autosave->lastAutosavePath());
}

void MainWindow::info(const QString& title, const QString& text)
{
    if (m_interactive)
        QMessageBox::information(this, title, text);
    else
        qInfo() << title << ":" << text;
}

void MainWindow::warn(const QString& title, const QString& text)
{
    if (m_interactive)
        QMessageBox::warning(this, title, text);
    else
        qWarning() << title << ":" << text;
}

// ================================================================ events
void MainWindow::closeEvent(QCloseEvent* e)
{
    if (const int pending = m_renderQueue->pendingCount(); pending > 0) {
        if (m_interactive &&
            QMessageBox::question(this, tr("Exports Running"),
                                  tr("%n export(s) are not finished. Stop them and quit?\n\n"
                                     "Unfinished videos are not saved (no broken files are left).", nullptr, pending)) !=
                QMessageBox::Yes) {
            e->ignore();
            return;
        }
        m_renderQueue->cancelAll();
        m_renderQueue->waitForIdle(60000);
    }
    if (!closeProject()) {
        e->ignore();
        return;
    }
    m_settings.setWindowGeometry(saveGeometry());
    m_settings.setWindowState(m_workspaceLayout);
    m_settings.sync();
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent* e)
{
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e)
{
    QStringList paths;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile())
            paths << u.toLocalFile();
    e->acceptProposedAction();
    if (paths.size() == 1 && paths.first().endsWith(QStringLiteral(".mfproj"), Qt::CaseInsensitive)) {
        openProject(paths.first());
        return;
    }
    importFiles(paths);
}

// ============================================================ templates
bool MainWindow::runBusy(const QString& label, int total,
                         const std::function<void(std::atomic<int>&, const std::atomic<bool>&)>& work)
{
    std::atomic<int> done{0};
    std::atomic<bool> cancel{false};
    QFutureWatcher<void> watcher;
    QEventLoop loop;
    connect(&watcher, &QFutureWatcher<void>::finished, &loop, &QEventLoop::quit);
    std::unique_ptr<QProgressDialog> dlg;
    QTimer tick;
    if (m_interactive) {
        dlg = std::make_unique<QProgressDialog>(label, tr("Cancel"), 0, std::max(0, total), this); // 0: busy, no percent
        dlg->setWindowTitle(tr("Working…"));
        dlg->setWindowModality(Qt::WindowModal);
        dlg->setMinimumDuration(300);
        dlg->setAutoClose(false);
        dlg->setAutoReset(false);
        connect(dlg.get(), &QProgressDialog::canceled, this, [&cancel] { cancel = true; });
        connect(&tick, &QTimer::timeout, this, [&] {
            if (total > 0)
                dlg->setValue(std::min(done.load(), total));
        });
        tick.start(50);
    }
    watcher.setFuture(QtConcurrent::run([&] { work(done, cancel); }));
    if (!watcher.isFinished())
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    watcher.waitForFinished();
    tick.stop();
    return !cancel.load();
}

const BeatInfo* MainWindow::beatsFor(const MediaItem& m)
{
    auto it = m_beats.find(m.id);
    if (it == m_beats.end()) {
        BeatInfo b;
        if (!m.missing && m.info.hasAudio)
            m_beatCache->cached(m, &b); // disk only, never analyses here
        it = m_beats.insert(m.id, b);
    }
    return it->valid() ? &*it : nullptr;
}

bool MainWindow::editBeatGrid(BeatEdit edit, int value)
{
    if (!m_project)
        return false;
    // The music clip: selected audio clip, else the audio clip under the playhead.
    const Flicks t = m_engine->position();
    const Clip* clip = nullptr;
    for (const QString& id : m_timelinePanel->timeline()->selectedClips()) {
        QString trackId;
        const Clip* c = m_project->timeline()->findClip(id, &trackId);
        if (c && m_project->timeline()->track(trackId)->type == TrackType::Audio)
            clip = c;
    }
    if (!clip)
        for (const Track& tr : m_project->timeline()->tracks())
            if (tr.type == TrackType::Audio)
                for (const Clip& c : tr.clips)
                    if (!clip && c.contains(t) && m_project->findMedia(c.mediaId))
                        clip = &c;
    if (!clip)
        return false;
    const MediaItem* m = m_project->findMedia(clip->mediaId);
    if (!m)
        return false;
    if (edit == BeatEdit::DetectAgain) {
        QFile::remove(m_beatCache->filePathFor(*m));
        m_beats.remove(m->id);
        detectBeatsInTimeline();
        return beatsFor(*m) != nullptr;
    }
    const BeatInfo* current = beatsFor(*m);
    if (!current)
        return false;
    BeatInfo b = *current;
    const Flicks st = clip->sourceTime(std::clamp(t, clip->start, clip->end() - 1)); // time in the music file
    const Flicks tolerance = std::max<Flicks>(b.beatIntervalAt(st) / 3, kFlicksPerSecond / 20);
    QString done;
    switch (edit) {
    case BeatEdit::BeatsPerBar:
        b.setBeatsPerBar(value, b.downbeats.isEmpty() ? -1 : b.downbeats.first());
        done = tr("%n beat(s) per bar.", nullptr, value);
        break;
    case BeatEdit::BarStartHere:
        b.setBeatsPerBar(b.beatsPerBar, st);
        done = tr("Bars now start at the playhead's beat.");
        break;
    case BeatEdit::MoveBeatHere:
        b.shiftTo(st, st); // the beat nearest the playhead lands on it, the rest follow
        done = tr("Beat grid moved to the playhead.");
        break;
    case BeatEdit::AddBeat:
        b.addBeat(st);
        done = tr("Beat added.");
        break;
    case BeatEdit::RemoveBeat:
        if (!b.removeBeat(st, tolerance))
            return false;
        done = tr("Beat removed.");
        break;
    case BeatEdit::DetectAgain:
        break;
    }
    m_beats[m->id] = b;
    m_beatCache->store(*m, b);
    m_timelinePanel->timeline()->update();
    statusBar()->showMessage(done + tr(" (Saved for \"%1\".)").arg(m->displayName()), 5000);
    return true;
}

int MainWindow::detectBeatsInTimeline()
{
    if (!m_project)
        return 0;
    QVector<MediaItem> todo;
    QSet<QString> seen;
    for (const Track& t : m_project->timeline()->tracks()) {
        if (t.type != TrackType::Audio)
            continue;
        for (const Clip& c : t.clips) {
            const MediaItem* m = m_project->findMedia(c.mediaId);
            if (m && !m->missing && m->info.hasAudio && !seen.contains(m->id) && !beatsFor(*m)) {
                seen.insert(m->id);
                todo.push_back(*m);
            }
        }
    }
    if (todo.isEmpty())
        return 0;
    QVector<BeatInfo> results(todo.size());
    BeatCache* cache = m_beatCache.get();
    runBusy(tr("Detecting beats…"), int(todo.size()), [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
        for (int i = 0; i < todo.size() && !cancel; ++i) {
            results[i] = cache->get(todo[i], &cancel);
            ++done;
        }
    });
    int n = 0;
    for (int i = 0; i < todo.size(); ++i)
        if (results[i].valid()) {
            m_beats[todo[i].id] = results[i];
            ++n;
            qInfo().noquote() << QStringLiteral("Beats: %1 — %2 BPM (%3-%4), %5 beats, %6 per bar")
                                     .arg(todo[i].displayName())
                                     .arg(results[i].bpm, 0, 'f', 1)
                                     .arg(results[i].minBpm, 0, 'f', 0)
                                     .arg(results[i].maxBpm, 0, 'f', 0)
                                     .arg(results[i].beats.size())
                                     .arg(results[i].beatsPerBar);
        }
    m_timelinePanel->timeline()->update();
    return n;
}

void MainWindow::onAutoEdit()
{
    AutoEditDialog dlg(this);
    enableDarkTitleBar(&dlg);
    warmUpAi(QStringLiteral("understand"), configuredModel(m_settings, QStringLiteral("understand")));
    warmUpAi(QStringLiteral("faces"), configuredModel(m_settings, QStringLiteral("faces")));
    dlg.setShowEditing(m_settings.autoEditShow());
    {
        const bool whisper = !configuredModel(m_settings, QStringLiteral("subtitles")).isEmpty();
        dlg.setSpeechAvailable(whisper && ai().available(),
                               !whisper ? tr("Needs the Whisper model (Tools → AI Model Manager).") : ai().status());
    }
    if (dlg.exec() == QDialog::Accepted) {
        const AutoEditRequest r = dlg.request();
        m_settings.setAutoEditShow(r.showEditing);
        autoEdit(r);
    }
    releaseAiModels();
    // Typed changes come next: the brain gets ready for them meanwhile.
    if (hasAutoEdit())
        if (const QString brain = configuredModel(m_settings, QStringLiteral("brain")); !brain.isEmpty())
            m_warming << ai().prepareChat(brain, wishesAsk({}, {}).system);
}

void MainWindow::onCreateFromTemplate()
{
    QStringList errors;
    const QVector<TemplateDef> templates =
        loadTemplates(QDir(AppPaths::dataRoot()).filePath(QStringLiteral("Templates")), &errors);
    for (const QString& e : errors)
        qWarning().noquote() << "Template:" << e;
    if (templates.isEmpty()) {
        warn(tr("No Templates"), tr("No templates could be loaded.\n\n%1").arg(errors.join(QLatin1Char('\n'))));
        return;
    }
    TemplateWizard wizard(templates, m_project.get(), m_thumbs, this);
    enableDarkTitleBar(&wizard);
    // The smart-choice models load while the options are being chosen.
    warmUpAi(QStringLiteral("understand"), configuredModel(m_settings, QStringLiteral("understand")));
    warmUpAi(QStringLiteral("faces"), configuredModel(m_settings, QStringLiteral("faces")));
    if (wizard.exec() != QDialog::Accepted) {
        releaseAiModels();
        return;
    }
    createFromTemplate(wizard.request());
    releaseAiModels();
}

void MainWindow::onLogoRevealStudio()
{
    QStringList errors;
    const QVector<TemplateDef> templates =
        loadTemplates(QDir(AppPaths::dataRoot()).filePath(QStringLiteral("Templates")), &errors);
    LogoRevealStudio studio(templates, m_project.get(), m_settings.folder(Folder::Temp), this);
    enableDarkTitleBar(&studio);
    if (studio.styleCount() == 0) {
        warn(tr("Logo Reveal Studio"), tr("No logo reveal styles could be loaded."));
        return;
    }
    if (studio.exec() != QDialog::Accepted)
        return;
    createFromTemplate(studio.request());
}

void MainWindow::onSaveAsTemplate()
{
    if (!m_project || m_project->timeline()->duration() <= 0) {
        info(tr("Save as Template"), tr("Put something on the timeline first."));
        return;
    }
    SaveTemplateDialog dlg(findTemplateInputs(*m_project), m_project->settings().name, this);
    enableDarkTitleBar(&dlg);
    if (dlg.exec() != QDialog::Accepted)
        return;
    saveTimelineAsTemplate(dlg.spec());
}

QString MainWindow::saveTimelineAsTemplate(const TemplateBuildSpec& spec)
{
    if (!m_project)
        return {};
    QStringList warnings;
    QString error;
    const QJsonObject tpl = buildTemplate(*m_project, spec, &warnings, &error);
    if (tpl.isEmpty()) {
        warn(tr("Save as Template"), error);
        return {};
    }
    const QString dir = QDir(AppPaths::dataRoot()).filePath(QStringLiteral("Templates"));
    const QString target = QDir(dir).filePath(tpl.value("id").toString() + QStringLiteral(".mftemplate.json"));
    if (m_interactive && QFileInfo::exists(target) &&
        QMessageBox::question(this, tr("Replace Template?"),
                              tr("A template called \"%1\" already exists. Replace it?").arg(tpl.value("name").toString())) !=
            QMessageBox::Yes)
        return {};
    const QString path = saveUserTemplate(tpl, dir, &error);
    if (path.isEmpty()) {
        warn(tr("Save as Template"), tr("The template could not be saved.\n\n%1").arg(error));
        return {};
    }
    qInfo().noquote() << "Saved template" << path << warnings.join(QStringLiteral("; "));
    statusBar()->showMessage(tr("Template \"%1\" saved").arg(tpl.value("name").toString()), 6000);
    if (m_interactive)
        info(tr("Template Saved"),
             tr("\"%1\" is now in File → Create Video from Template (category \"%2\").%3")
                 .arg(tpl.value("name").toString(), tpl.value("category").toString(),
                      warnings.isEmpty() ? QString() : QStringLiteral("\n\n") + warnings.join(QLatin1Char('\n'))));
    return path;
}

QHash<QString, ClipAnalysis> MainWindow::analyseClips(const QStringList& mediaIds, bool withAi, bool* cancelled,
                                                      bool frameDescriptions)
{
    QHash<QString, ClipAnalysis> out;
    if (cancelled)
        *cancelled = false;
    if (!m_project)
        return out;
    const auto freeModels = qScopeGuard([this] { releaseAiModels(); });
    // CLIP (optional): describes what each clip shows.
    QString clipDir, faceModel;
    if (withAi) {
        const QString model = configuredModel(m_settings, QStringLiteral("understand"));
        if (!model.isEmpty() && ai().supportsClip())
            clipDir = QFileInfo(model).absolutePath();
        faceModel = configuredModel(m_settings, QStringLiteral("faces"));
        if (!ai().supportsClip())
            faceModel.clear();
    }
    const QDir cacheDir(QDir(m_settings.folder(Folder::Cache)).filePath(QStringLiteral("clip-analysis")));
    QDir().mkpath(cacheDir.path());
    struct Job {
        QString id, path, key, cacheFile;
        bool video = false;
        ClipAnalysis result;
    };
    QVector<Job> jobs;
    QSet<QString> done;
    for (const QString& id : mediaIds) {
        const MediaItem* m = m_project->findMedia(id);
        if (!m || m->missing || done.contains(id) || (m->type != MediaType::Video && m->type != MediaType::Image))
            continue;
        done.insert(id);
        const QFileInfo fi(m->path);
        Job j;
        j.id = id;
        j.path = m->path;
        j.video = m->type == MediaType::Video;
        j.key = QStringLiteral("%1|%2|%3").arg(fi.absoluteFilePath()).arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch());
        j.cacheFile = cacheDir.filePath(QString::fromLatin1(QCryptographicHash::hash(j.key.toUtf8(), QCryptographicHash::Sha1).toHex()) +
                                        QStringLiteral(".json"));
        if (m_clipAnalyses.contains(j.key)) {
            j.result = m_clipAnalyses.value(j.key);
        } else if (QFile f(j.cacheFile); f.open(QIODevice::ReadOnly)) {
            j.result = ClipAnalysis::fromJson(QJsonDocument::fromJson(f.readAll()).object());
        }
        jobs.push_back(j);
    }
    QVector<int> todo;
    for (int i = 0; i < jobs.size(); ++i)
        if (!jobs[i].result.valid || (!clipDir.isEmpty() && jobs[i].result.embedding.isEmpty()) ||
            (!clipDir.isEmpty() && frameDescriptions && jobs[i].result.frameEmbeddings.isEmpty()) ||
            (!faceModel.isEmpty() && !jobs[i].result.facesDone))
            todo << i;
    if (!todo.isEmpty()) {
        QVector<float> good, bad;
        const bool ok = runBusy(tr("Finding the best moments of %n clip(s)…", nullptr, int(todo.size())), int(todo.size()) * 100,
                                [&](std::atomic<int>& progress, const std::atomic<bool>& cancel) {
            if (!clipDir.isEmpty()) {
                good = ai().clipTextEmbedding(clipDir, QStringLiteral("a beautiful, sharp, high quality photo"));
                bad = ai().clipTextEmbedding(clipDir, QStringLiteral("a blurry, dark, low quality photo"));
            }
            for (int n = 0; n < todo.size() && !cancel; ++n) {
                Job& j = jobs[todo[n]];
                if (!j.result.valid)
                    j.result = analyseClip(j.path, j.video, &cancel, [&](double f) { progress = n * 100 + int(f * 90); });
                if (!clipDir.isEmpty() && j.result.valid && j.result.embedding.isEmpty() && !cancel) {
                    // The clip's best-looking moment describes it.
                    QImage frame;
                    if (j.video) {
                        Flicks at = 0;
                        float best = -1;
                        for (const MomentSample& s : j.result.samples)
                            if (s.score > best) {
                                best = s.score;
                                at = s.time;
                            }
                        VideoDecoder dec;
                        if (dec.open(j.path, 2))
                            frame = dec.frameAt(at, QSize(448, 448));
                    } else {
                        frame = QImage(j.path);
                    }
                    j.result.embedding = ai().clipImageEmbedding(clipDir, frame);
                    progress = n * 100 + 92;
                    // CLIP's opinion of the picture adds to the classic quality.
                    if (!j.result.embedding.isEmpty() && !good.isEmpty() && !bad.isEmpty()) {
                        const double g = similarity(j.result.embedding, good), b = similarity(j.result.embedding, bad);
                        const double p = 1.0 / (1.0 + std::exp(-100.0 * (g - b)));
                        j.result.quality = 0.6 * j.result.quality + 0.4 * p;
                    }
                }
                // One description per second (what is shown when).
                if (!clipDir.isEmpty() && frameDescriptions && j.result.valid && j.result.frameEmbeddings.isEmpty() &&
                    !cancel) {
                    if (j.video) {
                        VideoDecoder dec;
                        if (dec.open(j.path, 2)) {
                            const Flicks step = j.result.duration > 600 * kFlicksPerSecond ? 3 * kFlicksPerSecond
                                                                                           : kFlicksPerSecond;
                            for (Flicks t = step / 2; t < j.result.duration && !cancel; t += step) {
                                const QVector<float> e = ai().clipImageEmbedding(clipDir, dec.frameAt(t, QSize(448, 448)));
                                if (e.isEmpty())
                                    break;
                                j.result.frameTimes << t;
                                j.result.frameEmbeddings << e;
                                progress = n * 100 + 92 + int(8.0 * double(t) / double(std::max<Flicks>(1, j.result.duration)));
                            }
                        }
                    } else if (!j.result.embedding.isEmpty()) {
                        j.result.frameTimes << 0;
                        j.result.frameEmbeddings << j.result.embedding;
                    }
                }
                // Faces once per second (and how much the main face smiles).
                if (!faceModel.isEmpty() && j.result.valid && !j.result.facesDone && !cancel) {
                    auto facesIn = [&](const QImage& frame, Flicks at) {
                        FrameFaces ff;
                        ff.time = at;
                        if (frame.isNull())
                            return ff;
                        const QVector<DetectedFace> found = ai().detectFaces(faceModel, frame);
                        ff.count = int(found.size());
                        const DetectedFace* main = nullptr;
                        for (const DetectedFace& f : found)
                            if (!main || f.box.width() * f.box.height() > main->box.width() * main->box.height())
                                main = &f;
                        if (main) {
                            ff.main = QRectF(main->box.x() / frame.width(), main->box.y() / frame.height(),
                                             main->box.width() / frame.width(), main->box.height() / frame.height());
                            if (!clipDir.isEmpty()) {
                                const QRectF crop = main->box.adjusted(-main->box.width() * 0.25, -main->box.height() * 0.25,
                                                                       main->box.width() * 0.25, main->box.height() * 0.25);
                                ff.smile = float(ai().smileScore(clipDir, frame.copy(crop.toAlignedRect())));
                            }
                        }
                        return ff;
                    };
                    if (j.video) {
                        VideoDecoder dec;
                        if (dec.open(j.path, 2)) {
                            const Flicks step = j.result.duration > 600 * kFlicksPerSecond ? 3 * kFlicksPerSecond
                                                                                           : kFlicksPerSecond;
                            for (Flicks t = step / 2; t < j.result.duration && !cancel; t += step)
                                j.result.faces << facesIn(dec.frameAt(t, QSize(960, 960)), t);
                        }
                    } else {
                        j.result.faces << facesIn(QImage(j.path), 0);
                    }
                    j.result.facesDone = !cancel;
                }
                progress = (n + 1) * 100;
            }
        });
        if (!ok) {
            if (cancelled)
                *cancelled = true;
            return {};
        }
        for (int i : todo) {
            const Job& j = jobs[i];
            if (!j.result.valid)
                continue;
            QFile f(j.cacheFile);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(QJsonDocument(j.result.toJson()).toJson(QJsonDocument::Compact));
        }
    }
    for (const Job& j : jobs)
        if (j.result.valid) {
            m_clipAnalyses.insert(j.key, j.result);
            out.insert(j.id, j.result);
        }
    return out;
}

bool MainWindow::applyLookFor(QHash<QString, ClipAnalysis>& analyses, const QString& lookFor)
{
    const QString model = configuredModel(m_settings, QStringLiteral("understand"));
    if (model.isEmpty() || !ai().supportsClip())
        return false;
    const QString dir = QFileInfo(model).absolutePath();
    // Several wishes separated by commas; each phrased the way CLIP was trained.
    QVector<QVector<float>> wish, neutral;
    for (QString w : lookFor.split(QRegularExpression(QStringLiteral("[,;\n]")), Qt::SkipEmptyParts)) {
        w = w.trimmed();
        if (w.isEmpty())
            continue;
        if (!w.startsWith(QLatin1String("a "), Qt::CaseInsensitive) && !w.startsWith(QLatin1String("an "), Qt::CaseInsensitive) &&
            !w.startsWith(QLatin1String("the "), Qt::CaseInsensitive))
            w = QStringLiteral("a photo of ") + w;
        const QVector<float> e = ai().clipTextEmbedding(dir, w);
        if (!e.isEmpty())
            wish << e;
    }
    for (const char* n : {"a photo", "a photo of a place", "a photo of an object", "a photo of something"}) {
        const QVector<float> e = ai().clipTextEmbedding(dir, QString::fromLatin1(n));
        if (!e.isEmpty())
            neutral << e;
    }
    if (wish.isEmpty())
        return false;
    for (ClipAnalysis& a : analyses)
        applyWish(a, wish, neutral);
    return true;
}

StoryPlan MainWindow::planClipStory(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses,
                                    const QString& category)
{
    QHash<QString, QVector<double>> scores;
    const QString model = configuredModel(m_settings, QStringLiteral("understand"));
    if (!model.isEmpty() && ai().supportsClip()) {
        const QString dir = QFileInfo(model).absolutePath();
        // Each role: its best matching description; then a softmax over the roles.
        QVector<QVector<QVector<float>>> roleText;
        for (const QStringList& prompts : storyRolePrompts()) {
            QVector<QVector<float>> v;
            for (const QString& p : prompts)
                if (const QVector<float> e = ai().clipTextEmbedding(dir, p); !e.isEmpty())
                    v << e;
            roleText << v;
        }
        for (const QString& id : ids) {
            const ClipAnalysis a = analyses.value(id);
            if (a.embedding.isEmpty())
                continue;
            QVector<double> logits;
            for (const auto& prompts : roleText) {
                double best = -1;
                for (const QVector<float>& t : prompts)
                    best = std::max(best, similarity(a.embedding, t));
                logits << 100.0 * best;
            }
            const double top = *std::max_element(logits.begin(), logits.end());
            double sum = 0;
            for (double& l : logits) {
                l = std::exp(l - top);
                sum += l;
            }
            for (double& l : logits)
                l /= sum;
            scores.insert(id, logits);
        }
        releaseAiModels();
    }
    return planStory(ids, analyses, scores, category);
}

bool MainWindow::autoEdit(const AutoEditRequest& r) { return runAutoEdit(r, false, tr("Auto Edit")); }

bool MainWindow::runAutoEdit(const AutoEditRequest& request, bool inPlace, const QString& undoText)
{
    if (request.files.isEmpty())
        return false;
    AutoEditRequest r = request; // the brain may choose the look
    // The user's instructions (a new edit): followed from the first cut.
    QVector<EditWish> later;
    OwnLook own;
    QStringList told;
    if (!inPlace) {
        m_plannedStory = {}; // "Change it" keeps the story planned for these clips
        m_instructionsAnswer.clear();
        if (!r.instructions.trimmed().isEmpty())
            told = followInstructions(r, &later, &own);
    }
    // A new edit (not a change to one): the brain chooses the style and the
    // look, when it is set up (what the instructions chose stays).
    const bool brainLooks = !inPlace && r.style.isEmpty() && request.effects.isEmpty() && request.particles.isEmpty() &&
                            request.motion.isEmpty() && !configuredModel(m_settings, QStringLiteral("brain")).isEmpty() &&
                            ai().supportsChat();
    auto takeLook = [&](const LookChoice& look) {
        if (!own.effects)
            r.effects = look.effects();
        if (!own.particles)
            r.particles = look.particles;
        if (!own.motion)
            r.motion = look.motion;
    };
    QElapsedTimer phase;
    phase.start();
    auto lap = [&phase](const char* what) {
        qInfo().noquote() << QStringLiteral("Auto Edit timing: %1 %2 ms").arg(QString::fromLatin1(what)).arg(phase.restart());
    };
    // 1. A project to work in (a new one unless the open one is empty;
    //    "Change it" works in the project of the last Auto Edit).
    if (!inPlace && (!m_project || m_project->timeline()->duration() > 0)) {
        ProjectSettings ps;
        ps.name = r.title.isEmpty() ? tr("Auto Edit %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh.mm")))
                                    : r.title;
        if (!newProject(ps, NewProjectDialog::uniqueFilePath(m_settings.folder(Folder::Projects), ps.name)))
            return false;
    }
    // 2. Import (the template step reuses these media items).
    QStringList toImport = r.files;
    if (!r.music.isEmpty())
        toImport << r.music;
    toImport.erase(std::remove_if(toImport.begin(), toImport.end(),
                                  [this](const QString& f) { return m_project->findMediaByPath(f) != nullptr; }),
                   toImport.end());
    if (!toImport.isEmpty()) {
        QVector<ImportOutcome> outcomes(toImport.size());
        ThumbnailCache* thumbs = m_thumbs;
        if (!runBusy(tr("Importing %n file(s)…", nullptr, int(toImport.size())), int(toImport.size()),
                     [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
                         for (int i = 0; i < toImport.size() && !cancel; ++i) {
                             outcomes[i] = MediaImporter::importOne(toImport[i], thumbs);
                             ++done;
                         }
                     }))
            return false;
        QVector<MediaItem> added;
        for (const ImportOutcome& o : outcomes)
            if (o.error.isEmpty() && !o.item.id.isEmpty())
                added << o.item;
        if (!added.isEmpty())
            m_project->undoStack()->push(std::make_unique<AddMediaCommand>(m_project.get(), added));
    }
    QStringList ids, usable;
    int vertical = 0;
    for (const QString& f : r.files)
        if (const MediaItem* m = m_project->findMediaByPath(f); m && (m->type == MediaType::Video || m->type == MediaType::Image)) {
            ids << m->id;
            usable << f;
            vertical += m->info.height > m->info.width;
        }
    if (ids.isEmpty()) {
        warn(tr("Auto Edit"), tr("None of the files could be opened as a video or a photo."));
        return false;
    }
    lap("import");
    const int undoStart = m_project->undoStack()->index();
    const ProjectSettings settingsBefore = m_project->settings();
    // The end: one undo step, the "Change it" panel, play.
    auto finish = [&](const TemplateDef& style, const QString& why, const QString& message) {
        applyAutoTweaks(r);
        m_extrasNote = applyAutoExtras(r);
        m_contextTimer.stop();
        rebuildRenderContext();
        m_lastAutoRequest = r;
        m_autoProject = m_project.get();
        m_lastAutoStyle = style.id;
        m_lastAutoStyleName = style.name;
        // Instructions that need the first cut: the length of a non-talk
        // video (it comes from its scenes). A talk was made to length.
        if (!later.isEmpty()) {
            QVector<EditWish> todo;
            const double now = time::toSeconds(m_project->timeline()->duration());
            for (const EditWish& w : later) {
                const bool fits = w.kind == EditWish::Kind::LengthSeconds && std::abs(now - w.seconds) <= std::max(3.0, w.seconds * 0.15);
                if (style.id == QLatin1String("talk") || fits)
                    told << QStringLiteral("✓ ") + w.understood + QStringLiteral(" — %1 s").arg(now, 0, 'f', 0);
                else
                    todo << w;
            }
            if (!todo.isEmpty())
                for (const QString& line : applyWishList(todo, r.instructions, false, {}, {}).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                    told << line;
        }
        collapseUndo(undoStart, settingsBefore, undoText);
        m_instructionsAnswer = told.join(QLatin1Char('\n'));
        m_lastShowSteps = 0;
        if (!inPlace && r.showEditing && (m_interactive || m_forceAutoShow))
            showAutoEditing(r, style, why, ids);
        showChangePanel(inPlace ? QString()
                                : tr("Made: %1 (%2 s).").arg(style.name).arg(time::toSeconds(m_project->timeline()->duration()), 0, 'f', 0) +
                                      (told.isEmpty() ? QString() : QStringLiteral("\n") + tr("Your instructions:") + QStringLiteral("\n") + m_instructionsAnswer));
        if (!inPlace)
            statusBar()->showMessage(message, 12000);
        if (m_interactive) {
            m_engine->seek(0);
            m_engine->play();
        }
        return true;
    };
    // 3. What do the clips show? (CLIP, when set up; cached for the next step.)
    bool cancelled = false;
    const QHash<QString, ClipAnalysis> analyses = analyseClips(ids, true, &cancelled);
    lap("analysis");
    if (cancelled)
        return false;
    QVector<QHash<QString, double>> perClip;
    const QString clipModel = configuredModel(m_settings, QStringLiteral("understand"));
    if (!clipModel.isEmpty() && ai().supportsClip()) {
        const QString dir = QFileInfo(clipModel).absolutePath();
        QVector<std::pair<QString, QVector<QVector<float>>>> styles;
        for (const auto& [key, prompts] : autoStylePrompts()) {
            QVector<QVector<float>> v;
            for (const QString& p : prompts)
                if (const QVector<float> e = ai().clipTextEmbedding(dir, p); !e.isEmpty())
                    v << e;
            styles.push_back({key, v});
        }
        for (const QString& id : ids) {
            const QVector<float> e = analyses.value(id).embedding;
            if (e.isEmpty())
                continue;
            QHash<QString, double> logits;
            double top = -1e9;
            for (const auto& [key, prompts] : styles) {
                double best = -1;
                for (const QVector<float>& t : prompts)
                    best = std::max(best, similarity(e, t));
                logits[key] = 100.0 * best;
                top = std::max(top, logits[key]);
            }
            double sum = 0;
            for (double& l : logits)
                sum += (l = std::exp(l - top));
            for (double& l : logits)
                l /= sum;
            perClip << logits;
        }
    }
    // 3b. What people say (Whisper, when set up): kept, never cut inside a word.
    m_autoSpeech.clear();
    // The editing brain is a big file: it loads while Whisper listens (only
    // loads: reading its instructions too would slow Whisper down ~3x).
    if (brainLooks || (r.speech && ai().supportsChat()))
        warmUpAi(QStringLiteral("brain"), configuredModel(m_settings, QStringLiteral("brain")));
    if (r.speech) {
        m_autoSpeech = listenToClips(ids, &cancelled);
        if (cancelled)
            return false;
        lap("speech");
    }
    // 3c. A talk (interview, vlog): the edit follows the sentences.
    m_talkText.clear();
    m_talkLines.clear();
    if ((r.style.isEmpty() || r.style == QLatin1String("talk")) && autoEditTalk(r, ids, analyses, vertical)) {
        lap("make the video");
        TemplateDef talk;
        talk.id = QStringLiteral("talk");
        talk.name = tr("Talking video");
        QString why = tr("people talk through most of it");
        if (brainLooks)
            if (const LookChoice look = brainLook(ids, analyses, r, {QStringLiteral("talk")}); look.valid) {
                takeLook(look);
                why += tr("; the look by the AI: %1").arg(look.summary().isEmpty() ? tr("natural") : look.summary());
            }
        if (r.captions)
            addSpeechCaptions(m_autoSpeech);
        QStringList music;
        for (const Track& t : m_project->timeline()->tracks())
            if (t.type == TrackType::Audio)
                for (const Clip& c : t.clips)
                    if (const MediaItem* m = m_project->findMedia(c.mediaId); m && m->type == MediaType::Audio)
                        music << c.id;
        if (!music.isEmpty())
            duckMusicUnderVoice(music);
        lap("captions and music level");
        return finish(talk, why,
                      tr("Auto Edit: talking video, %1. Change it with the buttons on the right; File → Export when ready.")
                          .arg(m_talkLines.value(0)));
    }
    AutoStyleChoice choice = chooseAutoStyle(perClip, vertical, int(ids.size()), r.format);
    if (!r.style.isEmpty() && r.style != QLatin1String("talk")) {
        choice.templateId = r.style;
        choice.why = inPlace ? tr("you asked for another style") : tr("you asked for this style");
    } else if (brainLooks) {
        // The format decides vertical; the brain chooses among the rest.
        const QStringList styles = choice.templateId == QLatin1String("social-ad")
                                       ? QStringList{QStringLiteral("social-ad")}
                                       : QStringList{QStringLiteral("event-slideshow"), QStringLiteral("product-ad")};
        // With enough clips the brain plans the story in the same answer
        // (one wait instead of two); otherwise only the look.
        LookChoice look;
        if (ids.size() >= 3 && ids.size() <= kStoryMaxClips) {
            const EditPlan plan = brainPlan(ids, analyses, r, styles);
            look = plan.look;
            if (plan.story.valid)
                m_plannedStory = {ids, plan.story};
        }
        if (!look.valid)
            look = brainLook(ids, analyses, r, styles);
        if (look.valid) {
            choice.templateId = look.style;
            choice.why = tr("the AI: %1 Look: %2").arg(look.why, look.summary().isEmpty() ? tr("natural") : look.summary());
            takeLook(look);
        }
    }
    TemplateDef tpl;
    for (const TemplateDef& t : loadTemplates(QDir(AppPaths::dataRoot()).filePath(QStringLiteral("Templates"))))
        if (t.id == choice.templateId)
            tpl = t;
    if (tpl.id.isEmpty()) {
        warn(tr("Auto Edit"), tr("The \"%1\" style is missing.").arg(choice.templateId));
        return false;
    }
    // 4. The video: every smart option on; the template's sample texts are
    //    left out (never invented), the title is used if given.
    TemplateRequest req;
    req.tpl = tpl;
    bool titleUsed = false;
    for (const TemplateSlot& s : tpl.inputs) {
        switch (s.type) {
        case TemplateSlot::Type::MediaList:
            req.fileLists[s.id] = usable;
            break;
        case TemplateSlot::Type::Audio:
            if (!r.music.isEmpty())
                req.files[s.id] = r.music;
            break;
        case TemplateSlot::Type::Text:
            req.texts[s.id] = !titleUsed && !r.title.isEmpty() ? r.title : QString();
            titleUsed = titleUsed || !r.title.isEmpty();
            break;
        case TemplateSlot::Type::TextList:
            req.texts[s.id] = QString();
            break;
        default:
            break;
        }
    }
    req.beatSync = !r.music.isEmpty();
    req.bestMoments = true;
    req.smartOrder = true;
    req.storyOrder = !perClip.isEmpty();
    req.preferPeople = !configuredModel(m_settings, QStringLiteral("faces")).isEmpty();
    req.askStory = false;
    req.autoMode = true;
    // The editing brain tells the story, when it is set up.
    req.brainStory = req.storyOrder && !configuredModel(m_settings, QStringLiteral("brain")).isEmpty() && ai().supportsChat();
    req.storyTitle = r.title;
    for (auto it = m_autoSpeech.cbegin(); it != m_autoSpeech.cend(); ++it)
        if (const MediaItem* m = m_project->findMedia(it.key()); m && it.value().size() >= 2) {
            req.speech[m->path] = it.value();
            req.keepSound << m->path;
        }
    req.newProject = false;
    req.sceneSeconds = r.sceneSeconds;
    req.canvas = tpl.canvas;
    req.fps = tpl.fps;
    // The (empty) project takes the style's canvas.
    ProjectSettings ps = m_project->settings();
    ps.width = tpl.canvas.width();
    ps.height = tpl.canvas.height();
    m_project->setSettings(ps);
    qInfo().noquote() << "Auto Edit:" << tpl.id << "-" << choice.why;
    if (!createFromTemplate(req))
        return false;
    lap("make the video");
    // Captions, and the music lowered while people speak.
    if (!req.keepSound.isEmpty()) {
        if (r.captions)
            addSpeechCaptions(m_autoSpeech);
        QStringList music;
        for (const Track& t : m_project->timeline()->tracks())
            if (t.type == TrackType::Audio)
                for (const Clip& c : t.clips)
                    if (const MediaItem* m = m_project->findMedia(c.mediaId); m && m->type == MediaType::Audio)
                        music << c.id;
        if (!music.isEmpty())
            duckMusicUnderVoice(music);
    }
    lap("captions and music level");
    return finish(tpl, choice.why,
                  tr("Auto Edit: %1 style (%2). Change it with the buttons on the right; File → Export when ready.")
                      .arg(tpl.name, choice.why));
}

QVector<int> MainWindow::brainRatings(const QVector<TalkSentence>& sentences)
{
    const QString model = configuredModel(m_settings, QStringLiteral("brain"));
    if (model.isEmpty() || sentences.size() < 2 || !ai().supportsChat())
        return {};
    QStringList texts;
    for (const TalkSentence& s : sentences)
        texts << s.text;
    const QByteArray key = QCryptographicHash::hash((QFileInfo(model).fileName() + texts.join(QChar(0x1f))).toUtf8(),
                                                    QCryptographicHash::Sha1);
    if (const auto it = m_brainRatings.constFind(key); it != m_brainRatings.constEnd())
        return *it;
    // On disk too: the same talk is understood once.
    const QDir dir(QDir(m_settings.folder(Folder::Cache)).filePath(QStringLiteral("brain")));
    QDir().mkpath(dir.path());
    const QString file = dir.filePath(QString::fromLatin1(key.toHex()) + QStringLiteral(".json"));
    if (QFile f(file); f.open(QIODevice::ReadOnly)) {
        const QVector<int> r = parseRatings(QString::fromUtf8(f.readAll()), int(texts.size()));
        if (!r.isEmpty())
            return m_brainRatings[key] = r;
    }
    const BrainAsk ask = rateSentencesAsk(texts);
    QString answer, error;
    QElapsedTimer t;
    t.start();
    runBusy(tr("Understanding what is said (%n sentence(s))…", nullptr, int(texts.size())), 0,
            [&](std::atomic<int>&, const std::atomic<bool>& cancel) {
        answer = ai().chat(model, ask.system, ask.user, ask.grammar, ask.maxTokens, &error, &cancel);
    });
    const QVector<int> r = parseRatings(answer, int(texts.size()));
    if (r.isEmpty()) {
        qWarning().noquote() << "Auto Edit brain: no usable answer" << error << answer.left(200);
        return {};
    }
    QStringList shown;
    for (int v : r)
        shown << QString::number(v);
    qInfo().noquote() << QStringLiteral("Auto Edit brain: %1 sentences rated in %2 ms: %3").arg(texts.size()).arg(t.elapsed()).arg(shown.join(' '));
    if (QFile f(file); f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(answer.toUtf8());
    return m_brainRatings[key] = r;
}

bool MainWindow::autoEditTalk(const AutoEditRequest& r, const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses,
                              int vertical)
{
    // Talking clips, and how much of the material they are.
    QStringList talkIds, others;
    Flicks talkTime = 0, otherTime = 0;
    int talkVertical = 0;
    for (const QString& id : ids) {
        const MediaItem* m = m_project->findMedia(id);
        if (!m)
            continue;
        if (m->type == MediaType::Video && m->info.hasAudio && isTalkingClip(m_autoSpeech.value(id), m->info.duration)) {
            talkIds << id;
            talkTime += m->info.duration;
            talkVertical += m->info.height > m->info.width;
        } else {
            others << id;
            otherTime += m->type == MediaType::Video ? m->info.duration : 3 * kFlicksPerSecond;
        }
    }
    if (talkIds.isEmpty() || (talkTime < otherTime && r.style != QLatin1String("talk")))
        return false;
    // The length: the full talk without filler, or the best sentences.
    const QStringList wanted = r.startWith.isEmpty() ? QStringList() : QStringList{r.startWith};
    QVector<TalkPlan> full;
    Flicks fullLength = 0;
    QHash<QString, QVector<int>> meaning; // the AI's understanding of each talk
    for (const QString& id : talkIds) {
        const auto an = analyses.constFind(id);
        meaning[id] = brainRatings(talkSentences(m_autoSpeech.value(id), an != analyses.constEnd() ? &*an : nullptr));
        full << planTalk(m_autoSpeech.value(id), m_project->findMedia(id)->info.duration, 0,
                         an != analyses.constEnd() ? &*an : nullptr, r.dropParts, wanted, meaning.value(id));
        fullLength += full.last().length;
    }
    Flicks target = 0;
    switch (r.length) {
    case 1: target = 30 * kFlicksPerSecond; break;
    case 2: target = 60 * kFlicksPerSecond; break;
    case 3: target = 0; break;
    default: target = fullLength <= 75 * kFlicksPerSecond ? 0 : 60 * kFlicksPerSecond; break;
    }
    if (r.targetSeconds > 0)
        target = time::fromSeconds(r.targetSeconds);
    TalkInput in;
    int sentences = 0, kept = 0, fillers = 0, repeats = 0, unclear = 0;
    for (int i = 0; i < talkIds.size(); ++i) {
        TalkPlan plan = full[i];
        if (target > 0 && fullLength > target) { // each talk its share
            const Flicks share = Flicks(double(target) * double(full[i].length) / double(std::max<Flicks>(1, fullLength)));
            const auto an = analyses.constFind(talkIds[i]);
            plan = planTalk(m_autoSpeech.value(talkIds[i]), m_project->findMedia(talkIds[i])->info.duration, share,
                            an != analyses.constEnd() ? &*an : nullptr, r.dropParts, wanted, meaning.value(talkIds[i]));
        }
        sentences += plan.sentences;
        kept += plan.kept;
        fillers += plan.fillers;
        repeats += plan.repeats;
        unclear += plan.unclear;
        // "Start with ...": that part first, the rest in the spoken order.
        if (!r.startWith.isEmpty())
            std::stable_partition(plan.segments.begin(), plan.segments.end(),
                                  [&](const TalkSegment& s) { return talkTextMatches(s.text, r.startWith); });
        if (!plan.segments.isEmpty())
            in.talks.push_back({talkIds[i], plan});
    }
    if (!r.startWith.isEmpty())
        std::stable_partition(in.talks.begin(), in.talks.end(), [&](const auto& t) {
            return !t.second.segments.isEmpty() && talkTextMatches(t.second.segments.first().text, r.startWith);
        });
    if (in.talks.isEmpty())
        return false;
    in.cutaways = others;
    in.analyses = analyses;
    if (!r.music.isEmpty())
        if (const MediaItem* m = m_project->findMediaByPath(r.music))
            in.musicId = m->id;
    in.title = r.title;
    const bool vert = r.format == 2 || (r.format == 0 && talkVertical * 2 >= int(talkIds.size()) && (talkVertical > 0 || vertical > 0));
    in.canvas = vert ? QSize(1080, 1920) : QSize(1920, 1080);
    ProjectSettings ps = m_project->settings();
    ps.width = in.canvas.width();
    ps.height = in.canvas.height();
    m_project->setSettings(ps);
    in.fps = ps.frameRate;
    const TalkResult res = buildTalkTracks(in, *m_project);
    if (res.duration <= 0)
        return false;
    m_project->undoStack()->push(std::make_unique<ReplaceTracksCommand>(m_project->timeline(), tr("Auto Edit"), res.tracks));
    m_talkText = res.clipText;
    // For the show (and the report).
    m_createReport = {};
    m_createReport.moments = analyses;
    for (const QString& id : others)
        if (!std::any_of(res.tracks.begin(), res.tracks.end(), [&](const Track& t) {
                return std::any_of(t.clips.begin(), t.clips.end(), [&](const Clip& c) { return c.mediaId == id; });
            }))
            m_createReport.leftOut[id] = tr("no room for it over the talk");
    m_talkLines << tr("kept %1 of %2 sentences (%3 s)").arg(kept).arg(sentences).arg(time::toSeconds(res.duration), 0, 'f', 0);
    QStringList dropped;
    if (fillers > 0)
        dropped << tr("%n filler bit(s) (\u201COkay.\u201D, \u201CUm.\u201D)", nullptr, fillers);
    if (repeats > 0)
        dropped << tr("%n repeat(s)", nullptr, repeats);
    if (unclear > 0)
        dropped << tr("%n sentence(s) that say nothing (AI)", nullptr, unclear);
    if (sentences - kept - fillers - repeats - unclear > 0)
        dropped << tr("%n less important sentence(s) for the length", nullptr, sentences - kept - fillers - repeats - unclear);
    if (!dropped.isEmpty())
        m_talkLines << dropped.join(QStringLiteral(", "));
    qInfo().noquote() << "Auto Edit: talking video -" << m_talkLines.join(QStringLiteral("; "));
    return true;
}

void MainWindow::collapseUndo(int start, const ProjectSettings& settingsBefore, const QString& text)
{
    UndoStack* u = m_project->undoStack();
    const QVector<Track> after = m_project->timeline()->tracks();
    while (u->index() > start && u->canUndo())
        u->undo();
    // (The canvas is not undone by the steps above: it is still the new one.)
    u->push(std::make_unique<AutoEditCommand>(m_project.get(), text, settingsBefore, after));
}

namespace {
bool isMusicTrack(const Track& t, const Project& p)
{
    if (t.type != TrackType::Audio)
        return false;
    for (const Clip& c : t.clips)
        if (const MediaItem* m = p.findMedia(c.mediaId); m && m->type == MediaType::Audio)
            return true;
    return false;
}
} // namespace

void MainWindow::applyAutoTweaks(const AutoEditRequest& r)
{
    QVector<Track> tracks = m_project->timeline()->tracks();
    const QSize canvas(m_project->settings().width, m_project->settings().height);
    bool changed = false;
    for (Track& t : tracks) {
        bool captions = false;
        for (Clip& c : t.clips) {
            if (!isCaption(c))
                continue;
            captions = true;
            if (r.captionScale != 1.0) {
                TextStyle ts = TextStyle::fromJson(c.content);
                ts.size = captionSize(canvas) * r.captionScale;
                ts.strokeWidth = ts.size * 0.07;
                c.content = ts.toJson();
                c.content[kSubtitleKey] = true;
                changed = true;
            }
            if (r.captionLift != 0) {
                c.props[prop::PosY].value = captionY(canvas) - r.captionLift * canvas.height();
                changed = true;
            }
            if (r.captionColour != 0) {
                TextStyle ts = TextStyle::fromJson(c.content);
                ts.fill = r.captionColour;
                ts.stroke = qGray(r.captionColour) < 60 ? 0xFFFFFFFF : 0xFF000000;
                c.content = ts.toJson();
                c.content[kSubtitleKey] = true;
                changed = true;
            }
        }
        if (captions && r.captionsHidden != t.hidden) {
            t.hidden = r.captionsHidden;
            changed = true;
        }
        if (r.musicDb != 0 && isMusicTrack(t, *m_project)) {
            t.volumeDb = r.musicDb;
            changed = true;
        }
    }
    if (changed)
        m_project->timeline()->setTracks(tracks);
}

namespace {
// Names of the tracks the look adds (found again by name when changing it).
const QString kTrackBackground = QStringLiteral("Background");
const QString kTrackBehind = QStringLiteral("Text behind");
const QString kTrackPeople = QStringLiteral("People");
const QString kTrackMask = QStringLiteral("People mask");
const QString kTrackNear = QStringLiteral("Background (near)");
const QString kTrackFocus = QStringLiteral("Focus map");
const QString kTrackEffects = QStringLiteral("Effects");
const QString kTrackParticles = QStringLiteral("Particles");
const QString kTrackLogo = QStringLiteral("Logo");
bool isLookTrack(const Track& t)
{
    return t.name == kTrackBackground || t.name == kTrackNear || t.name == kTrackFocus || t.name == kTrackBehind ||
           t.name == kTrackPeople || t.name == kTrackMask ||
           t.name == kTrackEffects || t.name == kTrackParticles || t.name == kTrackLogo;
}

void addLookEffect(Clip& c, LayerLook& look, const QString& type, const QHash<QString, double>& params)
{
    const EffectDef* def = findEffect(type);
    if (!def)
        return;
    EffectRef e;
    e.uid = Timeline::newId().left(8);
    e.type = type;
    for (const SettingDef& sd : def->settings)
        e.settings[sd.key] = sd.def;
    look.effects.push_back(e);
    for (const ParamDef& pd : def->params)
        c.props[effectPropertyName(e.uid, pd.key)].value = params.value(pd.key, pd.def);
}

double coverScaleFor(const MediaItem* m, QSize canvas)
{
    const QSizeF native = m && m->info.width > 0 ? QSizeF(m->info.width, m->info.height) : QSizeF(canvas);
    const QSizeF fit = native.scaled(QSizeF(canvas), Qt::KeepAspectRatio);
    return 100.0 * std::max(canvas.width() / fit.width(), canvas.height() / fit.height());
}
} // namespace

// How far up the words behind the people go (PosY), from where the people
// are in the first clips: the heads should cover a part of the words, not all.
double MainWindow::behindTextY(const QVector<std::pair<Clip, QString>>& clips, QSize canvas, QSizeF box, bool vertical) const
{
    const double fallback = -canvas.height() * (vertical ? 0.24 : 0.12);
    const int scale = 8; // a small map is enough
    const QSize mapSize(std::max(1, canvas.width() / scale), std::max(1, canvas.height() / scale));
    std::vector<float> sum(size_t(mapSize.width()) * mapSize.height(), 0.f);
    int frames = 0;
    for (const auto& [c, maskPath] : clips) {
        const MediaItem* m = m_project->findMedia(c.mediaId);
        if (!m || maskPath.isEmpty())
            continue;
        QVector<QImage> masks;
        if (maskPath.endsWith(QLatin1String(".mov"), Qt::CaseInsensitive)) {
            VideoDecoder dec;
            if (!dec.open(maskPath, 1))
                continue;
            for (int i = 0; i < 3; ++i)
                masks << dec.frameAt(c.sourceIn + c.duration * (2 * i + 1) / 6, QSize(320, 320));
        } else {
            masks << QImage(maskPath);
        }
        const Flicks mid = c.duration / 2;
        const QSizeF native = m->info.width > 0 ? QSizeF(m->info.width, m->info.height) : QSizeF(canvas);
        const QSizeF fit = native.scaled(QSizeF(canvas), Qt::KeepAspectRatio);
        const double sx = propertyValue(c.props, prop::ScaleX, c.sourceIn + mid) / 100.0;
        const double sy = propertyValue(c.props, prop::ScaleY, c.sourceIn + mid) / 100.0;
        const QPointF centre(canvas.width() / 2.0 + propertyValue(c.props, prop::PosX, c.sourceIn + mid),
                             canvas.height() / 2.0 + propertyValue(c.props, prop::PosY, c.sourceIn + mid));
        const QRectF rect(centre.x() - fit.width() * sx / 2, centre.y() - fit.height() * sy / 2, fit.width() * sx, fit.height() * sy);
        for (const QImage& mask : masks) {
            if (mask.isNull())
                continue;
            QImage one(mapSize, QImage::Format_ARGB32_Premultiplied);
            one.fill(Qt::black);
            QPainter p(&one);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(QRectF(rect.x() / scale, rect.y() / scale, rect.width() / scale, rect.height() / scale), mask);
            p.end();
            for (int y = 0; y < mapSize.height(); ++y) {
                const QRgb* line = reinterpret_cast<const QRgb*>(one.constScanLine(y));
                for (int x = 0; x < mapSize.width(); ++x)
                    sum[size_t(y) * mapSize.width() + x] += qGray(line[x]) / 255.f;
            }
            ++frames;
        }
    }
    if (frames == 0)
        return fallback;
    // Mean "person" in a box (0..1).
    auto covered = [&](double posY) {
        const QRectF r((canvas.width() - box.width()) / 2 / scale, (canvas.height() / 2.0 + posY - box.height() / 2) / scale,
                       box.width() / scale, box.height() / scale);
        const QRect ri = r.toAlignedRect().intersected(QRect(QPoint(0, 0), mapSize));
        if (ri.isEmpty())
            return 1.0;
        double total = 0;
        for (int y = ri.top(); y <= ri.bottom(); ++y)
            for (int x = ri.left(); x <= ri.right(); ++x)
                total += sum[size_t(y) * mapSize.width() + x];
        return total / (double(ri.width()) * ri.height() * frames);
    };
    double best = fallback, bestScore = 1e9;
    const double h = canvas.height(), lo = -h / 2 + box.height() / 2 + h * 0.04, hi = h * 0.15;
    for (double y = lo; y <= hi; y += h * 0.01) {
        // Some of the person over the words (about a third), high in the picture.
        const double score = std::abs(covered(y) - 0.3) + 0.5 * std::abs(y / h + (vertical ? 0.22 : 0.12));
        if (score < bestScore) {
            bestScore = score;
            best = y;
        }
    }
    return best;
}

QString MainWindow::ensurePeopleMask(const QString& mediaId, QString* maskId)
{
    return ensureMediaMap(mediaId, false, maskId);
}

QString MainWindow::ensureFocusMap(const QString& mediaId, QString* mapId)
{
    return ensureMediaMap(mediaId, true, mapId);
}

QString MainWindow::ensureMediaMap(const QString& mediaId, bool focus, QString* maskId)
{
    const MediaItem* m = m_project->findMedia(mediaId);
    if (!m)
        return tr("The clip is missing.");
    const QString model = configuredModel(m_settings, QStringLiteral("people"));
    if (model.isEmpty())
        return tr("needs the people model (Tools → AI Model Manager)");
    const QString depth = focus ? configuredModel(m_settings, QStringLiteral("depth")) : QString();
    if (focus && depth.isEmpty())
        return tr("needs the depth model (Tools → AI Model Manager)");
    const QFileInfo fi(m->path);
    const bool video = m->type == MediaType::Video;
    QString key = QStringLiteral("%1|%2|%3|%4").arg(fi.absoluteFilePath()).arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch())
                      .arg(QFileInfo(model).fileName());
    if (focus)
        key += QStringLiteral("|focus1|") + QFileInfo(depth).absolutePath();
    const QDir dir(QDir(m_settings.folder(Folder::Cache)).filePath(focus ? QStringLiteral("focus-maps") : QStringLiteral("people-masks")));
    QDir().mkpath(dir.path());
    const QString out = dir.filePath(QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex()) +
                                     (video ? QStringLiteral(".mov") : QStringLiteral(".png")));
    if (const MediaItem* done = m_project->findMediaByPath(QDir::fromNativeSeparators(out))) {
        *maskId = done->id;
        return {};
    }
    if (!QFileInfo::exists(out)) {
        QString error;
        AiService* service = &ai();
        const QString path = m->path;
        const QString busy = focus ? tr("Measuring how far away things are in “%1” (only the first time)…").arg(m->displayName())
                                   : tr("Finding the people in “%1” (only the first time)…").arg(m->displayName());
        const bool ok = runBusy(busy, 100, [&](std::atomic<int>& progress, const std::atomic<bool>& cancel) {
            if (video) {
                const VideoMatteResult res = focus ? focusMapVideo(*service, depth, model, path, out, 320, [&](int p) { progress = p; }, &cancel)
                                                   : peopleMaskVideo(*service, model, path, out, 640, [&](int p) { progress = p; }, &cancel);
                if (!res.ok && !res.cancelled)
                    error = res.error;
            } else {
                QImage img(path);
                if (img.width() > 1280 || img.height() > 1280)
                    img = img.scaled(1280, 1280, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                if (focus) {
                    const QImage map = focusMapOf(*service, depth, model, img, img.size().scaled(480, 480, Qt::KeepAspectRatio), &error);
                    if (!map.isNull())
                        map.convertToFormat(QImage::Format_RGB32).save(out);
                } else {
                    const QImage alpha = service->segmentPeople(model, img, &error);
                    if (!alpha.isNull())
                        alpha.convertToFormat(QImage::Format_RGB32).save(out);
                }
            }
            progress = 100;
        });
        if (!ok)
            return tr("cancelled");
        if (!error.isEmpty() || !QFileInfo::exists(out))
            return error.isEmpty() ? (focus ? tr("the depth could not be measured") : tr("the people could not be found")) : error;
    }
    const ImportOutcome o = MediaImporter::importOne(out, m_thumbs);
    if (!o.error.isEmpty() || o.item.id.isEmpty())
        return o.error.isEmpty() ? tr("the people mask could not be opened") : o.error;
    // Straight into the media pool, not as an undo step: Auto Edit folds its
    // steps into one, and the clips need their media after an undo too.
    m_project->insertMedia(m_project->mediaCount(), o.item);
    *maskId = o.item.id;
    return {};
}

QString MainWindow::applyAutoExtras(const AutoEditRequest& r, bool withMotion)
{
    const bool people = !r.behindText.trimmed().isEmpty() || r.background != 0;
    if (!people && r.effects.isEmpty() && r.particles.isEmpty() && r.logoFile.isEmpty() && r.motion.isEmpty())
        return {};
    QVector<Track> tracks = m_project->timeline()->tracks();
    const QSize canvas(m_project->settings().width, m_project->settings().height);
    const Flicks total = m_project->timeline()->duration();
    if (total <= 0)
        return {};
    auto isPicture = [&](const Clip& c) {
        const MediaItem* m = c.kind == ClipKind::Media ? m_project->findMedia(c.mediaId) : nullptr;
        return m && (m->type == MediaType::Video || m->type == MediaType::Image);
    };
    // The main picture: the video track with the most clips of the user's media.
    int main = -1, best = 0;
    for (int i = 0; i < tracks.size(); ++i) {
        if (tracks[i].type != TrackType::Video || isLookTrack(tracks[i]))
            continue;
        const int n = int(std::count_if(tracks[i].clips.begin(), tracks[i].clips.end(), isPicture));
        if (n > best) {
            best = n;
            main = i;
        }
    }
    if (main < 0)
        return {};
    QStringList notes;
    // Movement on the main picture (the people layer copies it, so they stay together).
    if (withMotion && !r.motion.isEmpty())
        for (Clip& c : tracks[main].clips)
            if (isPicture(c))
                applyMotionPresetRelative(c, r.motion == QLatin1String("shake") ? QStringLiteral("shake") : QStringLiteral("kenburns-in"),
                                          QSizeF(canvas), r.motion == QLatin1String("shake") ? 0.6 : 0.5);
    int insertAt = main + 1;
    if (people) {
        QHash<QString, QString> masks; // media id -> mask media id
        for (const Clip& c : tracks[main].clips)
            if (isPicture(c) && !masks.contains(c.mediaId)) {
                QString maskId;
                const QString err = ensurePeopleMask(c.mediaId, &maskId);
                if (!err.isEmpty()) {
                    notes << tr("Text behind / background: %1").arg(err);
                    masks.clear();
                    break;
                }
                masks.insert(c.mediaId, maskId);
            }
        if (!masks.isEmpty()) {
            Track bg, nearBg, focusMap, behind, front, mask;
            for (Track* t : {&bg, &nearBg, &focusMap, &behind, &front, &mask}) {
                t->id = Timeline::newId();
                t->type = TrackType::Video;
            }
            bg.name = kTrackBackground;
            nearBg.name = kTrackNear;
            focusMap.name = kTrackFocus;
            behind.name = kTrackBehind;
            front.name = kTrackPeople;
            mask.name = kTrackMask;
            // A new background.
            if (r.background == 1) {
                // The picture itself, blurred like a camera lens: far things
                // (black in the focus map) blur a lot, things near the person
                // a little. Without the depth model: one even lens blur.
                const double strong = std::min(canvas.width(), canvas.height()) * 0.03;
                const bool depth = !configuredModel(m_settings, QStringLiteral("depth")).isEmpty();
                QHash<QString, QString> maps; // media id -> focus map media id
                if (depth)
                    for (const Clip& c : tracks[main].clips)
                        if (isPicture(c) && !maps.contains(c.mediaId)) {
                            QString mapId;
                            const QString err = ensureFocusMap(c.mediaId, &mapId);
                            if (!err.isEmpty()) {
                                notes << tr("Camera blur: %1 (an even blur instead)").arg(err);
                                maps.clear();
                                break;
                            }
                            maps.insert(c.mediaId, mapId);
                        }
                for (const Clip& c : tracks[main].clips) {
                    if (!isPicture(c))
                        continue;
                    const bool graded = maps.contains(c.mediaId);
                    Clip b = c;
                    b.id = Timeline::newId();
                    b.linkId.clear();
                    LayerLook l = LayerLook::fromJson(b.look);
                    addLookEffect(b, l, QStringLiteral("lensblur"),
                                  {{QStringLiteral("radius"), graded ? strong : strong * 0.8}, {QStringLiteral("highlights"), 35.0}});
                    b.look = l.toJson();
                    bg.clips << b;
                    if (!graded)
                        continue;
                    Clip n = c;
                    n.id = Timeline::newId();
                    n.linkId.clear();
                    LayerLook nl = LayerLook::fromJson(n.look);
                    addLookEffect(n, nl, QStringLiteral("lensblur"), {{QStringLiteral("radius"), strong * 0.25}, {QStringLiteral("highlights"), 35.0}});
                    nl.matte = MatteMode::Luma;
                    n.look = nl.toJson();
                    nearBg.clips << n;
                    Clip k = c;
                    k.id = Timeline::newId();
                    k.linkId.clear();
                    k.mediaId = maps.value(c.mediaId);
                    LayerLook kl;
                    kl.in = nl.in;
                    kl.out = nl.out;
                    k.look = kl.toJson();
                    focusMap.clips << k;
                }
            } else if (r.background == 2) {
                SolidStyle st;
                st.color = r.backgroundColour ? r.backgroundColour : 0xFF101820;
                Clip b;
                b.id = Timeline::newId();
                b.kind = ClipKind::Solid;
                b.content = st.toJson();
                b.start = 0;
                b.duration = total;
                bg.clips << b;
            } else if (r.background == 3) {
                const MediaItem* bm = m_project->findMediaByPath(r.backgroundFile);
                if (!bm) {
                    const ImportOutcome o = MediaImporter::importOne(r.backgroundFile, m_thumbs);
                    if (o.error.isEmpty() && !o.item.id.isEmpty()) {
                        m_project->insertMedia(m_project->mediaCount(), o.item);
                        bm = m_project->findMedia(o.item.id);
                    }
                }
                if (!bm) {
                    notes << tr("The background file could not be opened.");
                } else {
                    // A video plays again from the start when it ends.
                    const Flicks each = bm->type == MediaType::Video && bm->info.duration > kFlicksPerSecond ? bm->info.duration : total;
                    for (Flicks t = 0; t < total; t += each) {
                        Clip b;
                        b.id = Timeline::newId();
                        b.mediaId = bm->id;
                        b.start = t;
                        b.duration = std::min(each, total - t);
                        b.props[prop::ScaleX].value = b.props[prop::ScaleY].value = coverScaleFor(bm, canvas);
                        bg.clips << b;
                    }
                }
            }
            // Big text behind the people.
            if (!r.behindText.trimmed().isEmpty()) {
                const QString text = r.behindText.trimmed();
                TextStyle ts;
                ts.text = text;
                ts.weight = 900;
                ts.fill = 0xFFFFFFFF;
                const bool vertical = canvas.height() > canvas.width();
                // As big as fits: the widest line measured in the real font (heavy capitals are wide).
                QFont font(ts.family);
                font.setPixelSize(100);
                font.setWeight(QFont::Black);
                const QFontMetricsF fm(font);
                double widest = 1;
                for (const QString& line : text.split(QLatin1Char('\n')))
                    widest = std::max(widest, fm.horizontalAdvance(line));
                const double perPixel = widest / 100.0; // line width per pixel of font size
                ts.size = std::min(canvas.width() * 0.9 / perPixel, std::min(canvas.width(), canvas.height()) * (vertical ? 0.26 : 0.3));
                ts.in.type = TextAnimation::Type::Pop;
                ts.in.unit = TextAnimation::Unit::Word;
                ts.in.duration = 0.5;
                ts.out.type = TextAnimation::Type::Fade;
                ts.out.unit = TextAnimation::Unit::Line;
                ts.out.duration = 0.4;
                Clip t;
                t.id = Timeline::newId();
                t.kind = ClipKind::Text;
                t.content = ts.toJson();
                t.start = 0;
                t.duration = r.behindSeconds > 0 ? std::min(total, time::fromSeconds(r.behindSeconds)) : total;
                // Where the words show best: partly behind the person (the head over them), not hidden.
                const double lines = text.count(QLatin1Char('\n')) + 1;
                const QSizeF box(std::min(canvas.width() * 0.92, perPixel * ts.size), ts.size * 1.1 * lines);
                QVector<std::pair<Clip, QString>> under;
                for (const Clip& c : tracks[main].clips)
                    if (isPicture(c) && masks.contains(c.mediaId) && c.start < t.start + t.duration && under.size() < 6)
                        under.push_back({c, m_project->findMedia(masks.value(c.mediaId)) ? m_project->findMedia(masks.value(c.mediaId))->path : QString()});
                t.props[prop::PosY].value = behindTextY(under, canvas, box, vertical);
                behind.clips << t;
            }
            // The people again, on top, cut out by their mask.
            for (const Clip& c : tracks[main].clips) {
                if (!isPicture(c) || !masks.contains(c.mediaId))
                    continue;
                Clip f = c;
                f.id = Timeline::newId();
                f.linkId.clear();
                LayerLook fl = LayerLook::fromJson(c.look);
                fl.matte = MatteMode::Luma; // (the effects stay, so the person looks the same as before)
                f.look = fl.toJson();
                front.clips << f;
                Clip k = c;
                k.id = Timeline::newId();
                k.linkId.clear();
                k.mediaId = masks.value(c.mediaId);
                LayerLook kl;
                kl.in = fl.in;
                kl.out = fl.out;
                k.look = kl.toJson();
                mask.clips << k;
            }
            QVector<Track> add;
            if (!bg.clips.isEmpty())
                add << bg;
            if (!nearBg.clips.isEmpty())
                add << nearBg << focusMap;
            if (!behind.clips.isEmpty())
                add << behind;
            add << front << mask;
            for (int i = 0; i < add.size(); ++i)
                tracks.insert(insertAt + i, add[i]);
            insertAt += int(add.size());
        }
    }
    // Above all the pictures (cut-aways too), below titles and captions.
    for (int i = 0; i < tracks.size(); ++i)
        if (tracks[i].type == TrackType::Video && std::any_of(tracks[i].clips.begin(), tracks[i].clips.end(), isPicture))
            insertAt = std::max(insertAt, i + 1);
    if (!r.effects.isEmpty()) {
        Clip a;
        a.id = Timeline::newId();
        a.kind = ClipKind::Adjustment;
        a.start = 0;
        a.duration = total;
        LayerLook l;
        for (const QString& e : r.effects) {
            if (e == QLatin1String("bw"))
                addLookEffect(a, l, QStringLiteral("colour"), {{QStringLiteral("saturation"), 0.0}, {QStringLiteral("contrast"), 12.0}});
            else if (e == QLatin1String("vintage")) {
                addLookEffect(a, l, QStringLiteral("colour"), {{QStringLiteral("saturation"), 70.0}, {QStringLiteral("temperature"), 25.0}, {QStringLiteral("contrast"), -8.0}});
                addLookEffect(a, l, QStringLiteral("grain"), {{QStringLiteral("amount"), 14.0}});
                addLookEffect(a, l, QStringLiteral("vignette"), {{QStringLiteral("amount"), 45.0}});
            } else if (e == QLatin1String("warm"))
                addLookEffect(a, l, QStringLiteral("colour"), {{QStringLiteral("temperature"), 30.0}, {QStringLiteral("saturation"), 110.0}});
            else if (e == QLatin1String("cool"))
                addLookEffect(a, l, QStringLiteral("colour"), {{QStringLiteral("temperature"), -30.0}});
            else if (e == QLatin1String("bright"))
                addLookEffect(a, l, QStringLiteral("colour"), {{QStringLiteral("exposure"), 0.35}, {QStringLiteral("contrast"), 6.0}});
            else if (e == QLatin1String("glow"))
                addLookEffect(a, l, QStringLiteral("glow"), {{QStringLiteral("threshold"), 55.0}, {QStringLiteral("intensity"), 80.0}});
            else if (e == QLatin1String("vignette"))
                addLookEffect(a, l, QStringLiteral("vignette"), {});
            else if (e == QLatin1String("grain"))
                addLookEffect(a, l, QStringLiteral("grain"), {{QStringLiteral("amount"), 16.0}});
        }
        a.look = l.toJson();
        Track t;
        t.id = Timeline::newId();
        t.name = kTrackEffects;
        t.clips << a;
        tracks.insert(insertAt++, t);
    }
    if (!r.particles.isEmpty()) {
        bool ok = false;
        const ParticleStyle ps = particlePreset(r.particles, canvas.width(), canvas.height(), &ok);
        if (ok) {
            Clip p;
            p.id = Timeline::newId();
            p.kind = ClipKind::Particles;
            p.content = ps.toJson();
            p.start = 0;
            p.duration = total;
            Track t;
            t.id = Timeline::newId();
            t.name = kTrackParticles;
            t.clips << p;
            tracks.insert(insertAt++, t);
        }
    }
    if (!r.logoFile.isEmpty()) {
        const MediaItem* lm = m_project->findMediaByPath(r.logoFile);
        if (!lm) {
            const ImportOutcome o = MediaImporter::importOne(r.logoFile, m_thumbs);
            if (o.error.isEmpty() && !o.item.id.isEmpty()) {
                m_project->insertMedia(m_project->mediaCount(), o.item);
                lm = m_project->findMedia(o.item.id);
            }
        }
        if (!lm) {
            notes << tr("The logo file could not be opened.");
        } else {
            const QSizeF native = lm->info.width > 0 ? QSizeF(lm->info.width, lm->info.height) : QSizeF(200, 200);
            const QSizeF fit = native.scaled(QSizeF(canvas), Qt::KeepAspectRatio);
            const double want = std::min(canvas.width(), canvas.height()) * 0.2; // the logo's width
            const double scale = want / fit.width();
            const double w = fit.width() * scale, h = fit.height() * scale, margin = std::min(canvas.width(), canvas.height()) * 0.05;
            Clip l;
            l.id = Timeline::newId();
            l.mediaId = lm->id;
            l.start = 0;
            l.duration = total;
            l.props[prop::ScaleX].value = l.props[prop::ScaleY].value = 100.0 * scale;
            const bool right = r.logoCorner == 1 || r.logoCorner == 3, bottom = r.logoCorner >= 2;
            l.props[prop::PosX].value = (right ? 1 : -1) * (canvas.width() / 2.0 - margin - w / 2);
            l.props[prop::PosY].value = (bottom ? 1 : -1) * (canvas.height() / 2.0 - margin - h / 2);
            Track t;
            t.id = Timeline::newId();
            t.name = kTrackLogo;
            t.clips << l;
            tracks.push_back(t); // on top of everything
            // (video tracks are drawn in order; audio tracks are not pictures)
        }
    }
    m_project->timeline()->setTracks(tracks);
    return notes.join(QLatin1Char('\n'));
}

void MainWindow::readAutoTweaks(AutoEditRequest& r) const
{
    // From the timeline as it is now (after any undo), so a rebuilt video
    // keeps what was changed by hand or with the buttons.
    const QSize canvas(m_project->settings().width, m_project->settings().height);
    bool music = false, captions = false;
    for (const Track& t : m_project->timeline()->tracks()) {
        for (const Clip& c : t.clips) {
            if (!captions && isCaption(c)) {
                captions = true;
                r.captionScale = TextStyle::fromJson(c.content).size / captionSize(canvas);
                r.captionLift = (captionY(canvas) - c.props.value(prop::PosY).value) / std::max(1, canvas.height());
                r.captionsHidden = t.hidden;
                const quint32 fill = TextStyle::fromJson(c.content).fill;
                r.captionColour = fill == 0xFFFFFFFF ? 0 : fill;
            }
            if (!music && t.type == TrackType::Audio)
                if (const MediaItem* m = m_project->findMedia(c.mediaId); m && m->type == MediaType::Audio) {
                    music = true;
                    r.music = m->path;
                    r.musicDb = t.volumeDb;
                }
        }
    }
    if (!music)
        r.music.clear();
    // The look: what is still on the timeline (after an undo, gone parts stay gone).
    auto track = [&](const QString& name) -> const Track* {
        for (const Track& t : m_project->timeline()->tracks())
            if (t.name == name && !t.clips.isEmpty())
                return &t;
        return nullptr;
    };
    if (const Track* t = track(QStringLiteral("Text behind"))) {
        r.behindText = TextStyle::fromJson(t->clips.first().content).text;
        const Flicks shown = t->clips.first().duration;
        r.behindSeconds = shown < m_project->timeline()->duration() - kFlicksPerSecond / 10 ? time::toSeconds(shown) : 0;
    } else {
        r.behindText.clear();
    }
    const bool peopleLayer = track(QStringLiteral("People")) != nullptr;
    if (!track(QStringLiteral("Background")) || !peopleLayer)
        r.background = 0;
    if (!track(QStringLiteral("Effects")))
        r.effects.clear();
    if (const Track* t = track(QStringLiteral("Particles")))
        r.particles = ParticleStyle::fromJson(t->clips.first().content).preset;
    else
        r.particles.clear();
    if (!track(QStringLiteral("Logo")))
        r.logoFile.clear();
}

bool MainWindow::hasAutoEdit() const
{
    return m_project && m_autoProject == m_project.get() && !m_lastAutoRequest.files.isEmpty();
}

void MainWindow::showChangePanel(const QString& result)
{
    if (!m_changePanel)
        return;
    m_changePanel->setTalk(m_lastAutoStyle == QLatin1String("talk"));
    if (!result.isEmpty())
        m_changePanel->setResult(result);
    m_changeDock->show();
    m_changeDock->raise();
}

QString MainWindow::rebuildAutoEdit(const AutoEditRequest& r, const QString& text, int lengthCheck, bool styleResult)
{
    const double before = time::toSeconds(m_project->timeline()->duration());
    const QString styleBefore = m_lastAutoStyle, styleNameBefore = m_lastAutoStyleName;
    const AutoEditRequest requestBefore = m_lastAutoRequest;
    if (!runAutoEdit(r, true, tr("Change: %1").arg(text)))
        return tr("That did not work; the video is unchanged.");
    const double after = time::toSeconds(m_project->timeline()->duration());
    if (lengthCheck != 0 && (lengthCheck < 0 ? after > before - 1.0 : after < before + 1.0)) {
        m_project->undoStack()->undo();
        m_lastAutoStyle = styleBefore;
        m_lastAutoStyleName = styleNameBefore;
        m_lastAutoRequest = requestBefore;
        return lengthCheck < 0 ? tr("It is already as short as it can be.")
                               : tr("It is already as long as it can be (everything worth keeping is in).");
    }
    const QString note = m_extrasNote.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(m_extrasNote);
    if (lengthCheck != 0)
        return tr("%1: %2 s → %3 s").arg(text).arg(before, 0, 'f', 0).arg(after, 0, 'f', 0) + note;
    if (styleResult)
        return tr("Style: %1 (%2 s)").arg(m_lastAutoStyleName).arg(after, 0, 'f', 0) + note;
    return tr("%1 (%2 s)").arg(text).arg(after, 0, 'f', 0) + note;
}

QStringList MainWindow::talkSentencesOnTimeline() const
{
    // The talk's parts in the order they are seen ("Sentence 1, 2, ..." in the show).
    QVector<std::pair<Flicks, QString>> parts;
    for (const Track& t : m_project->timeline()->tracks())
        for (const Clip& c : t.clips)
            if (const auto it = m_talkText.constFind(c.id); it != m_talkText.constEnd())
                parts.push_back({c.start, *it});
    std::sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    QStringList out;
    for (const auto& p : parts)
        out << p.second;
    return out;
}

QString MainWindow::askForLook(const QString& kind)
{
    if (kind == QLatin1String("music"))
        return QFileDialog::getOpenFileName(this, tr("Choose Music"), QString(),
                                            tr("Audio (*.mp3 *.wav *.m4a *.aac *.flac *.ogg *.opus)"));
    if (kind == QLatin1String("background"))
        return QFileDialog::getOpenFileName(this, tr("Choose a Background (picture or video)"), QString(),
                                            tr("Pictures and videos (*.png *.jpg *.jpeg *.webp *.bmp *.mp4 *.mov *.mkv *.webm *.avi)"));
    if (kind == QLatin1String("logo"))
        return QFileDialog::getOpenFileName(this, tr("Choose the Logo"), QString(),
                                            tr("Pictures (*.png *.jpg *.jpeg *.webp *.svg *.bmp)"));
    if (kind == QLatin1String("text"))
        return QInputDialog::getText(this, tr("Text Behind the People"), tr("The words:")).trimmed();
    return {};
}

QString MainWindow::changeLook(const AutoEditRequest& r, const QString& text)
{
    if (r.motion != m_lastAutoRequest.motion) { // the movement is part of the edit itself
        AutoEditRequest again = r;
        again.style = m_lastAutoStyle;
        return rebuildAutoEdit(again, text, 0, false);
    }
    // Take the look away and put the new one on (the edit stays as it is).
    const QVector<Track> before = m_project->timeline()->tracks();
    QVector<Track> plain;
    for (const Track& t : before)
        if (!isLookTrack(t))
            plain << t;
    m_project->timeline()->setTracks(plain);
    const QString note = applyAutoExtras(r, false);
    const QVector<Track> after = m_project->timeline()->tracks();
    m_project->timeline()->setTracks(before);
    m_project->undoStack()->push(std::make_unique<ReplaceTracksCommand>(m_project->timeline(), tr("Change: %1").arg(text), after));
    m_lastAutoRequest = r;
    m_extrasNote = note;
    return note.isEmpty() ? tr("done") : note;
}

QStringList MainWindow::followInstructions(AutoEditRequest& r, QVector<EditWish>* later, OwnLook* own)
{
    // Read without the last video's sentences (they are not this video's).
    const QString lastStyle = m_lastAutoStyle;
    m_lastAutoStyle.clear();
    bool byBrain = false;
    QStringList commands;
    const QVector<EditWish> wishes = readWishes(r.instructions, &byBrain, &commands);
    m_lastAutoStyle = lastStyle;
    auto ask = [this](const QString& kind) { return m_interactive ? askForLook(kind) : QString(); };
    QStringList lines;
    bool unknown = false;
    for (const EditWish& w : wishes) {
        using K = EditWish::Kind;
        bool done = true;
        QString note;
        const int steps = std::max(1, int(std::lround(w.amount)));
        switch (w.kind) {
        case K::Format:
            r.format = w.format;
            break;
        case K::Style:
            r.style = w.style;
            break;
        case K::LengthSeconds:
        case K::Shorter:
        case K::Longer:
            // A talk: its length is chosen while it is made. Other videos:
            // after the first cut (their length comes from the scenes).
            if (w.kind == K::LengthSeconds)
                r.targetSeconds = w.seconds;
            else
                r.length = w.kind == K::Shorter ? 1 : 3;
            later->push_back(w);
            continue;
        case K::FullLength:
            r.length = 3;
            r.targetSeconds = 1e6;
            break;
        case K::CaptionsOn:
            if (!r.speech) {
                done = false;
                note = tr("captions need the speech model (Whisper)");
            }
            r.captions = r.speech;
            r.captionsHidden = false;
            break;
        case K::CaptionsOff:
            r.captions = false;
            break;
        case K::CaptionsBigger:
        case K::CaptionsSmaller:
            r.captionScale = std::clamp(r.captionScale * std::pow(w.kind == K::CaptionsBigger ? 1.15 : 1 / 1.15, steps), 0.5, 2.2);
            break;
        case K::CaptionsHigher:
        case K::CaptionsLower:
            r.captionLift = std::clamp(r.captionLift + (w.kind == K::CaptionsHigher ? 0.04 : -0.04) * steps, -0.3, 0.6);
            break;
        case K::CaptionColour:
            r.captionColour = w.colour;
            break;
        case K::MusicOff:
            r.music.clear();
            break;
        case K::MusicQuieter:
        case K::MusicLouder:
            r.musicDb = std::clamp(r.musicDb + (w.kind == K::MusicLouder ? 4.0 : -4.0) * steps, -24.0, 6.0);
            break;
        case K::MusicChange: {
            const QString file = ask(QStringLiteral("music"));
            if (file.isEmpty()) {
                done = false;
                note = r.music.isEmpty() ? tr("choose the song under Music") : tr("the song under Music is used");
            } else {
                r.music = QDir::fromNativeSeparators(file);
            }
            break;
        }
        case K::OtherStyle:
            done = false;
            note = tr("it chooses the style; name one to have it (event, product ad, social ad, talking video)");
            break;
        case K::DropPart:
        case K::StartWith:
            if (w.sentence > 0 || w.text.trimmed().isEmpty()) {
                done = false;
                note = tr("sentence numbers work once the video is made; say what the part is about");
            } else if (w.kind == K::DropPart) {
                r.dropParts << w.text;
            } else {
                r.startWith = w.text;
            }
            break;
        case K::Title:
            r.title = w.text;
            break;
        case K::NoTitle:
            r.title.clear();
            break;
        case K::TextBehind: {
            const QString words = w.text.isEmpty() ? ask(QStringLiteral("text")) : w.text;
            if (words.isEmpty()) {
                done = false;
                note = tr("which words? Put them in quotes: \"MEAL PLAN\" behind me");
            } else {
                r.behindText = words;
                r.behindSeconds = w.seconds;
            }
            break;
        }
        case K::NoTextBehind:
            r.behindText.clear();
            break;
        case K::Background:
            r.background = w.background;
            if (w.background == 2)
                r.backgroundColour = w.colour;
            if (w.background == 3) {
                const QString file = QFileInfo::exists(w.text) ? w.text : ask(QStringLiteral("background"));
                if (file.isEmpty()) {
                    r.background = 0;
                    done = false;
                    note = tr("choose the picture or video for it (Change it → Background) once the video is made");
                } else {
                    r.backgroundFile = QDir::fromNativeSeparators(file);
                }
            }
            break;
        case K::Logo: {
            const QString file = QFileInfo::exists(w.text) ? w.text : ask(QStringLiteral("logo"));
            if (file.isEmpty()) {
                done = false;
                note = tr("choose the logo picture (Change it → Logo) once the video is made");
            } else {
                r.logoFile = QDir::fromNativeSeparators(file);
                r.logoCorner = w.corner;
            }
            break;
        }
        case K::NoLogo:
            r.logoFile.clear();
            break;
        case K::Particles:
            r.particles = w.text;
            own->particles = true;
            break;
        case K::Effect:
        case K::NoEffects: {
            static const QStringList colourLooks{QStringLiteral("bw"), QStringLiteral("vintage"), QStringLiteral("warm"),
                                                 QStringLiteral("cool"), QStringLiteral("bright")};
            if (w.kind == K::NoEffects) {
                r.effects.clear();
            } else if (w.off) {
                r.effects.removeAll(w.text);
            } else if (!r.effects.contains(w.text)) {
                if (colourLooks.contains(w.text)) // one colour look at a time
                    r.effects.erase(std::remove_if(r.effects.begin(), r.effects.end(),
                                                   [&](const QString& e) { return colourLooks.contains(e); }),
                                    r.effects.end());
                r.effects << w.text;
            }
            own->effects = true;
            break;
        }
        case K::Motion:
            r.motion = w.text;
            own->motion = true;
            break;
        case K::Undo:
            done = false;
            note = tr("nothing to undo yet");
            break;
        case K::NotYet:
            done = false;
            break;
        case K::Unknown:
            unknown = true;
            done = false;
            break;
        }
        lines << (done ? QStringLiteral("✓ ") : QStringLiteral("✗ ")) + w.understood + (note.isEmpty() ? QString() : QStringLiteral(" — ") + note);
    }
    if (unknown)
        lines << tr("Try, for example: %1").arg(wishExamples().mid(0, 5).join(QStringLiteral(" · ")));
    if (byBrain)
        lines << tr("(understood by the editing brain: %1)").arg(commands.join(QStringLiteral(" · ")));
    return lines;
}

QVector<EditWish> MainWindow::readWishes(const QString& prompt, bool* byBrain, QStringList* commands)
{
    QVector<EditWish> wishes = understandWishes(prompt);
    // The rules are instant and exact for the words they know; anything they
    // don't understand (other words, another language) goes to the brain.
    auto known = [](const QVector<EditWish>& ws) {
        return int(std::count_if(ws.begin(), ws.end(), [](const EditWish& w) { return w.kind != EditWish::Kind::Unknown; }));
    };
    *byBrain = false;
    if (known(wishes) < wishes.size()) {
        const QVector<EditWish> ai = brainWishes(prompt, commands);
        if (!ai.isEmpty() && known(ai) >= known(wishes)) {
            wishes = ai;
            *byBrain = true;
        }
    }
    return wishes;
}

QString MainWindow::applyWishes(const QString& prompt, const std::function<QString(const QString& kind)>& ask)
{
    bool byBrain = false;
    QStringList commands;
    const QVector<EditWish> wishes = hasAutoEdit() ? readWishes(prompt, &byBrain, &commands) : understandWishes(prompt);
    return applyWishList(wishes, prompt, byBrain, commands, ask);
}

QString MainWindow::applyWishList(const QVector<EditWish>& wishes, const QString& prompt, bool byBrain, const QStringList& commands,
                                  const std::function<QString(const QString& kind)>& ask)
{
    if (wishes.isEmpty())
        return tr("Type what to change, for example: %1").arg(wishExamples().mid(0, 4).join(QStringLiteral(" · ")));
    if (!hasAutoEdit())
        return tr("Make a video with Auto Edit first.");
    // Undo on its own.
    if (wishes.size() == 1 && wishes.first().kind == EditWish::Kind::Undo) {
        if (!m_project->undoStack()->canUndo())
            return tr("Nothing to undo.");
        const QString text = m_project->undoStack()->undoText();
        m_project->undoStack()->undo();
        return tr("✓ Undone: %1").arg(text);
    }
    const int start = m_project->undoStack()->index();
    const ProjectSettings settingsBefore = m_project->settings();
    const bool interactive = m_interactive;
    m_interactive = false; // play once at the end, not after each part
    QStringList lines;
    bool unknown = false;
    for (const EditWish& w : wishes) {
        using K = EditWish::Kind;
        QString result;
        bool done = true;
        auto repeat = [&](AutoChange c) {
            QString res;
            for (int i = 0; i < std::max(1, int(std::lround(w.amount))); ++i)
                res = changeAutoEdit(c);
            return res;
        };
        auto request = [&] {
            AutoEditRequest r = m_lastAutoRequest;
            r.showEditing = false;
            readAutoTweaks(r);
            return r;
        };
        const bool talk = m_lastAutoStyle == QLatin1String("talk");
        switch (w.kind) {
        case K::Undo:
            result = tr("(undo works on its own; type just \"undo\")");
            done = false;
            break;
        case K::Shorter: result = repeat(AutoChange::Shorter); break;
        case K::Longer: result = repeat(AutoChange::Longer); break;
        case K::CaptionsBigger: result = repeat(AutoChange::CaptionsBigger); break;
        case K::CaptionsSmaller: result = repeat(AutoChange::CaptionsSmaller); break;
        case K::CaptionsHigher: result = repeat(AutoChange::CaptionsHigher); break;
        case K::CaptionsLower: result = repeat(AutoChange::CaptionsLower); break;
        case K::MusicQuieter: result = repeat(AutoChange::MusicQuieter); break;
        case K::MusicLouder: result = repeat(AutoChange::MusicLouder); break;
        case K::MusicOff: result = changeAutoEdit(AutoChange::MusicOff); break;
        case K::OtherStyle: result = changeAutoEdit(AutoChange::OtherStyle); break;
        case K::MusicChange: {
            const QString file = ask ? ask(QStringLiteral("music")) : QString();
            if (file.isEmpty()) {
                result = tr("choose the song with Music → Change…");
                done = false;
            } else {
                result = changeAutoEdit(AutoChange::MusicChange, file);
            }
            break;
        }
        case K::CaptionsOn:
        case K::CaptionsOff: {
            bool hidden = true, any = false;
            for (const Track& t : m_project->timeline()->tracks())
                if (std::any_of(t.clips.begin(), t.clips.end(), isCaption)) {
                    any = true;
                    hidden = t.hidden;
                }
            const bool wantOn = w.kind == K::CaptionsOn;
            if (any && hidden != wantOn)
                result = wantOn ? tr("they are already on") : tr("they are already off");
            else if (!any && !wantOn)
                result = tr("there are no captions");
            else
                result = changeAutoEdit(AutoChange::CaptionsOnOff);
            break;
        }
        case K::CaptionColour: {
            AutoEditRequest r = request();
            QVector<Track> tracks = m_project->timeline()->tracks();
            bool any = false;
            for (Track& t : tracks)
                for (Clip& c : t.clips)
                    if (isCaption(c)) {
                        TextStyle ts = TextStyle::fromJson(c.content);
                        ts.fill = w.colour;
                        ts.stroke = qGray(w.colour) < 60 ? 0xFFFFFFFF : 0xFF000000; // dark text: light outline
                        c.content = ts.toJson();
                        c.content[kSubtitleKey] = true;
                        any = true;
                    }
            if (!any) {
                result = tr("there are no captions");
                break;
            }
            r.captionColour = w.colour;
            m_project->undoStack()->push(std::make_unique<ReplaceTracksCommand>(m_project->timeline(), w.understood, tracks));
            m_lastAutoRequest = r;
            result = tr("done");
            break;
        }
        case K::LengthSeconds:
        case K::FullLength: {
            AutoEditRequest r = request();
            r.style = m_lastAutoStyle;
            const double now = time::toSeconds(m_project->timeline()->duration());
            if (talk) {
                r.targetSeconds = w.kind == K::FullLength ? 1e6 : w.seconds;
            } else if (w.kind == K::FullLength) {
                r.sceneSeconds = 0;
            } else {
                double sum = 0;
                int n = 0;
                for (const Track& t : m_project->timeline()->tracks())
                    if (t.type == TrackType::Video)
                        for (const Clip& c : t.clips)
                            if (c.kind == ClipKind::Media) {
                                sum += time::toSeconds(c.duration);
                                ++n;
                            }
                const double scene = n > 0 ? sum / n : 3.0;
                r.sceneSeconds = std::clamp(scene * w.seconds / std::max(1.0, now), 0.4, 15.0);
            }
            result = rebuildAutoEdit(r, w.understood, 0, false);
            const double after = time::toSeconds(m_project->timeline()->duration());
            if (w.kind == K::LengthSeconds && std::abs(after - w.seconds) > std::max(3.0, w.seconds * 0.2))
                result += after < w.seconds ? tr(" (that is all there is worth keeping)") : tr(" (as close as the clips allow)");
            break;
        }
        case K::Style:
        case K::Format: {
            AutoEditRequest r = request();
            r.targetSeconds = r.sceneSeconds = 0;
            if (w.kind == K::Style) {
                r.style = w.style;
            } else {
                r.format = w.format;
                r.style = talk ? QStringLiteral("talk") : QString(); // other styles: the one that fits the format
            }
            result = rebuildAutoEdit(r, w.understood, 0, true);
            if (w.kind == K::Style && w.style == QLatin1String("talk") && m_lastAutoStyle != QLatin1String("talk"))
                result = tr("nobody talks through these clips, so it can't be edited by the sentences");
            break;
        }
        case K::DropPart:
        case K::StartWith: {
            if (!talk) {
                result = tr("this works for talking videos (an interview, a vlog)");
                done = false;
                break;
            }
            const QStringList parts = talkSentencesOnTimeline();
            QString asked = w.text;
            if (w.sentence != 0) {
                const int i = w.sentence < 0 ? int(parts.size()) - 1 : w.sentence - 1;
                if (i < 0 || i >= parts.size()) {
                    result = tr("there are only %n sentence(s)", nullptr, int(parts.size()));
                    done = false;
                    break;
                }
                asked = parts[i];
            }
            AutoEditRequest r = request();
            r.style = QStringLiteral("talk");
            double removed = 0;
            int hits = 0;
            for (const Track& t : m_project->timeline()->tracks())
                for (const Clip& c : t.clips)
                    if (const auto it = m_talkText.constFind(c.id); it != m_talkText.constEnd() && talkTextMatches(*it, asked)) {
                        removed += time::toSeconds(c.duration);
                        ++hits;
                    }
            if (w.kind == K::DropPart) {
                if (hits == 0) {
                    result = tr("no part of the video says that");
                    done = false;
                    break;
                }
                if (hits >= parts.size()) {
                    result = tr("that is the whole video; nothing was removed");
                    done = false;
                    break;
                }
                r.dropParts << asked;
                r.startWith = talkTextMatches(r.startWith, asked) ? QString() : r.startWith;
                r.targetSeconds = std::max(3.0, time::toSeconds(m_project->timeline()->duration()) - removed);
            } else {
                r.startWith = asked;
                r.dropParts.erase(std::remove_if(r.dropParts.begin(), r.dropParts.end(),
                                                 [&](const QString& d) { return talkTextMatches(asked, d) || talkTextMatches(d, asked); }),
                                  r.dropParts.end());
                if (r.targetSeconds <= 0)
                    r.targetSeconds = time::toSeconds(m_project->timeline()->duration());
            }
            result = rebuildAutoEdit(r, w.understood, 0, false);
            break;
        }
        case K::Title:
        case K::NoTitle: {
            AutoEditRequest r = request();
            r.style = m_lastAutoStyle;
            r.title = w.kind == K::Title ? w.text : QString();
            result = rebuildAutoEdit(r, w.understood, 0, false);
            break;
        }
        case K::TextBehind:
        case K::NoTextBehind: {
            AutoEditRequest r = request();
            if (w.kind == K::TextBehind) {
                QString words = w.text;
                if (words.isEmpty())
                    words = ask ? ask(QStringLiteral("text")) : QString();
                if (words.isEmpty()) {
                    result = tr("which words? Put them in quotes: \"MEAL PLAN\" behind me");
                    done = false;
                    break;
                }
                r.behindText = words;
                r.behindSeconds = w.seconds;
            } else if (r.behindText.isEmpty()) {
                result = tr("there is no text behind the people");
                done = false;
                break;
            } else {
                r.behindText.clear();
            }
            result = changeLook(r, w.understood);
            done = !result.contains(QLatin1String("model")) && !result.contains(QLatin1String("could not"));
            break;
        }
        case K::Background: {
            AutoEditRequest r = request();
            r.background = w.background;
            if (w.background == 2)
                r.backgroundColour = w.colour;
            if (w.background == 3) {
                QString file = w.text;
                if (!QFileInfo::exists(file))
                    file = ask ? ask(QStringLiteral("background")) : QString();
                if (file.isEmpty()) {
                    result = tr("choose the picture or video for it");
                    done = false;
                    break;
                }
                r.backgroundFile = QDir::fromNativeSeparators(file);
            }
            result = changeLook(r, w.understood);
            done = !result.contains(QLatin1String("model")) && !result.contains(QLatin1String("could not"));
            break;
        }
        case K::Logo:
        case K::NoLogo: {
            AutoEditRequest r = request();
            if (w.kind == K::NoLogo) {
                if (r.logoFile.isEmpty()) {
                    result = tr("there is no logo");
                    done = false;
                    break;
                }
                r.logoFile.clear();
            } else {
                QString file = QFileInfo::exists(w.text) ? w.text : r.logoFile;
                if (file.isEmpty())
                    file = ask ? ask(QStringLiteral("logo")) : QString();
                if (file.isEmpty()) {
                    result = tr("choose the logo picture");
                    done = false;
                    break;
                }
                r.logoFile = QDir::fromNativeSeparators(file);
                r.logoCorner = w.corner;
            }
            result = changeLook(r, w.understood);
            break;
        }
        case K::Particles: {
            AutoEditRequest r = request();
            r.particles = w.text;
            result = changeLook(r, w.understood);
            break;
        }
        case K::Effect:
        case K::NoEffects: {
            AutoEditRequest r = request();
            static const QStringList colourLooks{QStringLiteral("bw"), QStringLiteral("vintage"), QStringLiteral("warm"),
                                                 QStringLiteral("cool"), QStringLiteral("bright")};
            if (w.kind == K::NoEffects) {
                r.effects.clear();
            } else if (w.off) {
                r.effects.removeAll(w.text);
            } else if (!r.effects.contains(w.text)) {
                if (colourLooks.contains(w.text)) // one colour look at a time
                    r.effects.erase(std::remove_if(r.effects.begin(), r.effects.end(),
                                                   [&](const QString& e) { return colourLooks.contains(e); }),
                                    r.effects.end());
                r.effects << w.text;
            }
            result = changeLook(r, w.understood);
            break;
        }
        case K::Motion: {
            AutoEditRequest r = request();
            r.style = m_lastAutoStyle;
            r.motion = w.text;
            if (r.motion == m_lastAutoRequest.motion) {
                result = r.motion.isEmpty() ? tr("it is already still") : tr("it already moves like that");
                done = false;
                break;
            }
            result = changeLook(r, w.understood);
            break;
        }
        case K::NotYet:
            done = false;
            break;
        case K::Unknown:
            unknown = true;
            done = false;
            break;
        }
        if (result.startsWith(w.understood)) // "Shorter: 65 s → 42 s" -> "65 s → 42 s"
            result = result.mid(w.understood.size()).remove(QRegularExpression(QStringLiteral(R"(^[:\s]+)"))).trimmed();
        if (result.startsWith(QLatin1Char('(')) && result.endsWith(QLatin1Char(')')))
            result = result.mid(1, result.size() - 2); // "(5 s)" -> "5 s"
        lines << (done ? QStringLiteral("✓ ") : QStringLiteral("✗ ")) + w.understood + (result.isEmpty() ? QString() : QStringLiteral(" — ") + result);
    }
    m_interactive = interactive;
    if (m_project->undoStack()->index() > start) {
        QString text = prompt.simplified();
        if (text.size() > 40)
            text = text.left(39) + QStringLiteral("…");
        collapseUndo(start, settingsBefore, tr("Change: %1").arg(text));
        m_contextTimer.stop();
        rebuildRenderContext();
        if (m_interactive) {
            m_engine->seek(0);
            m_engine->play();
        }
    }
    if (unknown)
        lines << tr("Try, for example: %1").arg(wishExamples().mid(0, 5).join(QStringLiteral(" · ")));
    if (byBrain)
        lines << tr("(understood by the editing brain: %1)").arg(commands.join(QStringLiteral(" · ")));
    return lines.join(QLatin1Char('\n'));
}

QVector<ClipWords> MainWindow::clipWords(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses, bool* anyWords)
{
    // What each clip shows, in words (CLIP, when set up).
    const QString clipModel = configuredModel(m_settings, QStringLiteral("understand"));
    const QString dir = clipModel.isEmpty() ? QString() : QFileInfo(clipModel).absolutePath();
    if (!dir.isEmpty() && ai().supportsClip() && (m_sceneDir != dir || m_sceneEmbeddings.size() != sceneWords().size())) {
        m_sceneEmbeddings.clear();
        for (const QString& w : sceneWords()) {
            const QVector<float> e = ai().clipTextEmbedding(dir, QStringLiteral("a photo of ") + w);
            if (e.isEmpty()) {
                m_sceneEmbeddings.clear();
                break;
            }
            m_sceneEmbeddings << e;
        }
        m_sceneDir = m_sceneEmbeddings.isEmpty() ? QString() : dir;
    }
    QVector<ClipWords> clips;
    if (anyWords)
        *anyWords = false;
    for (const QString& id : ids) {
        const MediaItem* m = m_project->findMedia(id);
        if (!m)
            continue;
        const ClipAnalysis a = analyses.value(id);
        ClipWords c;
        c.video = m->type == MediaType::Video;
        c.seconds = time::toSeconds(a.valid ? a.duration : m->info.duration);
        c.vertical = m->info.height > m->info.width;
        c.quality = a.valid ? a.quality : 0.5;
        c.people = a.facesDone ? 0 : -1;
        for (const FrameFaces& f : a.faces) {
            c.people = std::max(c.people, f.count);
            c.smiles = c.smiles || (f.count > 0 && f.smile > 0.5f);
        }
        if (a.valid && !a.samples.isEmpty()) {
            double act = 0;
            for (const MomentSample& sm : a.samples)
                act += sm.activity;
            c.motion = act / a.samples.size();
        }
        if (!a.embedding.isEmpty() && !m_sceneEmbeddings.isEmpty()) {
            QVector<std::pair<double, int>> best;
            for (int i = 0; i < m_sceneEmbeddings.size(); ++i)
                best.push_back({similarity(a.embedding, m_sceneEmbeddings[i]), i});
            std::sort(best.begin(), best.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
            for (int i = 0; i < std::min<int>(2, int(best.size())); ++i)
                c.shows << sceneWords()[best[i].second];
            if (anyWords)
                *anyWords = true;
        }
        for (const SpokenWord& w : m_autoSpeech.value(id))
            c.said += w.text + QLatin1Char(' ');
        c.said = c.said.simplified();
        clips << c;
    }
    return clips;
}

QString MainWindow::askBrain(const BrainAsk& ask, const QString& tag, const QString& busyText,
                             const std::function<bool(const QString&)>& usable)
{
    const QString model = configuredModel(m_settings, QStringLiteral("brain"));
    if (model.isEmpty() || !ai().supportsChat())
        return {};
    // The same question is answered once (on disk too).
    const QByteArray key = QCryptographicHash::hash((QFileInfo(model).fileName() + ask.system + ask.user).toUtf8(),
                                                    QCryptographicHash::Sha1);
    const QDir cache(QDir(m_settings.folder(Folder::Cache)).filePath(QStringLiteral("brain")));
    QDir().mkpath(cache.path());
    const QString file = cache.filePath(tag + QLatin1Char('-') + QString::fromLatin1(key.toHex()) + QStringLiteral(".json"));
    QString answer, error;
    if (QFile f(file); f.open(QIODevice::ReadOnly))
        answer = QString::fromUtf8(f.readAll());
    if (usable(answer))
        return answer;
    QElapsedTimer t;
    t.start();
    runBusy(busyText, 0, [&](std::atomic<int>&, const std::atomic<bool>& cancel) {
        answer = ai().chat(model, ask.system, ask.user, ask.grammar, ask.maxTokens, &error, &cancel);
    });
    qInfo().noquote() << QStringLiteral("Auto Edit brain: %1 in %2 ms: %3").arg(tag).arg(t.elapsed()).arg(answer.isEmpty() ? error : answer);
    if (!usable(answer))
        return {};
    if (QFile f(file); f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(answer.toUtf8());
    return answer;
}

LookChoice MainWindow::brainLook(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses,
                                 const AutoEditRequest& r, const QStringList& styles)
{
    if (configuredModel(m_settings, QStringLiteral("brain")).isEmpty() || !ai().supportsChat() || styles.isEmpty())
        return {};
    bool anyWords = false;
    const QVector<ClipWords> clips = clipWords(ids, analyses, &anyWords);
    QString said;
    for (const ClipWords& c : clips)
        if (!c.said.isEmpty())
            said += c.said + QLatin1Char(' ');
    if (!anyWords && said.trimmed().isEmpty())
        return {}; // nothing to judge by: the rules choose
    const BrainAsk ask = lookAsk(describeClips(clips, said, !r.music.isEmpty(), r.title), styles);
    return parseLook(askBrain(ask, QStringLiteral("look"), tr("Choosing the style and the look…"),
                              [&](const QString& a) { return parseLook(a, styles).valid; }),
                     styles);
}

EditPlan MainWindow::brainPlan(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses,
                               const AutoEditRequest& r, const QStringList& styles)
{
    if (configuredModel(m_settings, QStringLiteral("brain")).isEmpty() || !ai().supportsChat() || styles.isEmpty())
        return {};
    bool anyWords = false;
    const QVector<ClipWords> clips = clipWords(ids, analyses, &anyWords);
    if (clips.size() != ids.size() || !anyWords)
        return {}; // nothing to judge by: the rules decide
    const int n = int(clips.size());
    const BrainAsk ask = planAsk(clips, styles, !r.music.isEmpty(), r.title);
    return parsePlan(askBrain(ask, QStringLiteral("plan"), tr("Choosing the style, the look and the story…"),
                              [&](const QString& a) { return parsePlan(a, styles, n).valid; }),
                     styles, n);
}

StoryChoice MainWindow::brainStory(const QStringList& ids, const QHash<QString, ClipAnalysis>& analyses,
                                   const QString& templateIdOrCategory, const QString& title)
{
    if (ids.size() < 3 || ids.size() > kStoryMaxClips || configuredModel(m_settings, QStringLiteral("brain")).isEmpty() ||
        !ai().supportsChat())
        return {};
    bool anyWords = false;
    const QVector<ClipWords> clips = clipWords(ids, analyses, &anyWords);
    if (clips.size() != ids.size() || !anyWords)
        return {}; // nothing to judge by: the rules decide
    const int n = int(clips.size());
    const BrainAsk ask = storyAsk(clips, storyKind(templateIdOrCategory), title);
    return parseStory(askBrain(ask, QStringLiteral("story"), tr("Planning the story of %n clip(s)…", nullptr, n),
                               [n](const QString& a) { return parseStory(a, n).valid; }),
                      n);
}

QVector<EditWish> MainWindow::brainWishes(const QString& prompt, QStringList* commands)
{
    const QString model = configuredModel(m_settings, QStringLiteral("brain"));
    if (model.isEmpty() || !ai().supportsChat())
        return {};
    const QStringList sentences = m_lastAutoStyle == QLatin1String("talk") ? talkSentencesOnTimeline() : QStringList();
    const BrainAsk ask = wishesAsk(prompt, sentences);
    QString answer, error;
    QElapsedTimer t;
    t.start();
    runBusy(tr("Understanding what you asked…"), 0, [&](std::atomic<int>&, const std::atomic<bool>& cancel) {
        answer = ai().chat(model, ask.system, ask.user, ask.grammar, ask.maxTokens, &error, &cancel);
    });
    const QVector<EditWish> out = wishesFromAnswer(answer, commands);
    qInfo().noquote() << QStringLiteral("Auto Edit brain: wish read in %1 ms: %2").arg(t.elapsed()).arg(answer.isEmpty() ? error : answer);
    return out;
}

QString MainWindow::changeAutoEdit(AutoChange change, const QString& file)
{
    if (!hasAutoEdit())
        return tr("Make a video with Auto Edit first.");
    AutoEditRequest r = m_lastAutoRequest;
    r.showEditing = false;
    readAutoTweaks(r);
    const QSize canvas(m_project->settings().width, m_project->settings().height);
    QVector<Track> tracks = m_project->timeline()->tracks();
    const double before = time::toSeconds(m_project->timeline()->duration());
    const bool talk = m_lastAutoStyle == QLatin1String("talk");
    Flicks focus = 0; // where to play from afterwards

    // Small changes: done on the timeline as it is (one undo step).
    auto instant = [&](const QString& text) {
        m_project->undoStack()->push(std::make_unique<ReplaceTracksCommand>(m_project->timeline(), tr("Change: %1").arg(text), tracks));
        m_lastAutoRequest = r;
        m_contextTimer.stop();
        rebuildRenderContext();
        if (m_interactive) {
            m_engine->seek(focus);
            m_engine->play();
        }
        return text;
    };
    // Bigger changes: the video is made again with the new wish (the clip
    // check and the speech are remembered, so it is quick).
    auto rebuild = [&](const QString& text) {
        return rebuildAutoEdit(r, text, change == AutoChange::Shorter ? -1 : change == AutoChange::Longer ? 1 : 0,
                               change == AutoChange::OtherStyle);
    };
    auto captionClips = [&] {
        QVector<Clip*> out;
        for (Track& t : tracks)
            for (Clip& c : t.clips)
                if (isCaption(c))
                    out << &c;
        return out;
    };

    switch (change) {
    case AutoChange::CaptionsBigger:
    case AutoChange::CaptionsSmaller: {
        const QVector<Clip*> caps = captionClips();
        if (caps.isEmpty())
            return tr("There are no captions (they come from the speech).");
        const double f = change == AutoChange::CaptionsBigger ? 1.15 : 1.0 / 1.15;
        if (r.captionScale * f > 2.2 || r.captionScale * f < 0.5)
            return change == AutoChange::CaptionsBigger ? tr("The captions are already as big as they go.")
                                                        : tr("The captions are already as small as they go.");
        r.captionScale *= f;
        for (Clip* c : caps) {
            TextStyle ts = TextStyle::fromJson(c->content);
            ts.size = captionSize(canvas) * r.captionScale;
            ts.strokeWidth = ts.size * 0.07;
            c->content = ts.toJson();
            c->content[kSubtitleKey] = true;
        }
        focus = caps.first()->start;
        return instant(change == AutoChange::CaptionsBigger ? tr("Bigger captions") : tr("Smaller captions"));
    }
    case AutoChange::CaptionsHigher:
    case AutoChange::CaptionsLower: {
        const QVector<Clip*> caps = captionClips();
        if (caps.isEmpty())
            return tr("There are no captions (they come from the speech).");
        const double lift = r.captionLift + (change == AutoChange::CaptionsHigher ? 0.04 : -0.04);
        const double y = captionY(canvas) - lift * canvas.height();
        if (y < -0.42 * canvas.height() || y > 0.44 * canvas.height())
            return change == AutoChange::CaptionsHigher ? tr("The captions are already at the top.")
                                                        : tr("The captions are already at the bottom.");
        r.captionLift = lift;
        for (Clip* c : caps)
            c->props[prop::PosY].value = y;
        focus = caps.first()->start;
        return instant(change == AutoChange::CaptionsHigher ? tr("Captions higher") : tr("Captions lower"));
    }
    case AutoChange::CaptionsOnOff: {
        for (Track& t : tracks)
            if (std::any_of(t.clips.begin(), t.clips.end(), isCaption)) {
                t.hidden = !t.hidden;
                r.captionsHidden = t.hidden;
                return instant(t.hidden ? tr("Captions off") : tr("Captions on"));
            }
        if (m_autoSpeech.isEmpty())
            return tr("Captions need speech: make the video with \"Keep what people say\" (needs the Whisper model).");
        const int start = m_project->undoStack()->index();
        const ProjectSettings ps = m_project->settings();
        if (addSpeechCaptions(m_autoSpeech) == 0)
            return tr("No speech was found for captions.");
        r.captions = true;
        r.captionsHidden = false;
        applyAutoTweaks(r);
        collapseUndo(start, ps, tr("Change: Captions on"));
        m_lastAutoRequest = r;
        rebuildRenderContext();
        return tr("Captions on");
    }
    case AutoChange::MusicQuieter:
    case AutoChange::MusicLouder: {
        Track* music = nullptr;
        for (Track& t : tracks)
            if (!music && isMusicTrack(t, *m_project))
                music = &t;
        if (!music)
            return tr("There is no music. Use \"Change…\" to add some.");
        const double db = music->volumeDb + (change == AutoChange::MusicLouder ? 4.0 : -4.0);
        if (db > 6.0 || db < -24.0)
            return change == AutoChange::MusicLouder ? tr("The music is already as loud as it goes.")
                                                     : tr("The music is already as quiet as it goes.");
        music->volumeDb = r.musicDb = db;
        return instant(change == AutoChange::MusicLouder ? tr("Music louder (%1 dB)").arg(db, 0, 'f', 0)
                                                         : tr("Music quieter (%1 dB)").arg(db, 0, 'f', 0));
    }
    case AutoChange::MusicOff: {
        bool removed = false;
        for (Track& t : tracks)
            if (isMusicTrack(t, *m_project)) {
                t.clips.erase(std::remove_if(t.clips.begin(), t.clips.end(),
                                             [&](const Clip& c) {
                                                 const MediaItem* m = m_project->findMedia(c.mediaId);
                                                 return m && m->type == MediaType::Audio;
                                             }),
                              t.clips.end());
                removed = true;
            }
        if (!removed)
            return tr("There is no music.");
        r.music.clear();
        return instant(tr("Music off"));
    }
    case AutoChange::MusicChange:
        if (file.isEmpty())
            return {};
        r.music = file;
        r.style = m_lastAutoStyle;
        return rebuild(tr("New music: %1").arg(QFileInfo(file).completeBaseName()));
    case AutoChange::Shorter:
    case AutoChange::Longer: {
        const bool shorter = change == AutoChange::Shorter;
        r.style = m_lastAutoStyle;
        if (talk) {
            r.targetSeconds = shorter ? std::max(10.0, before * 0.65) : before * 1.5;
        } else {
            double sum = 0;
            int n = 0;
            for (const Track& t : tracks)
                if (t.type == TrackType::Video)
                    for (const Clip& c : t.clips)
                        if (c.kind == ClipKind::Media) {
                            sum += time::toSeconds(c.duration);
                            ++n;
                        }
            const double scene = n > 0 ? sum / n : 3.0;
            r.sceneSeconds = std::clamp(scene * (shorter ? 0.7 : 1.4), 0.5, 10.0);
        }
        return rebuild(shorter ? tr("Shorter") : tr("Longer"));
    }
    case AutoChange::OtherStyle: {
        // The styles that fit these clips, after the current one.
        QStringList styles;
        bool canTalk = false;
        for (const QString& f : r.files)
            if (const MediaItem* m = m_project->findMediaByPath(f); m && m->type == MediaType::Video)
                canTalk = canTalk || isTalkingClip(m_autoSpeech.value(m->id), m->info.duration);
        if (canTalk)
            styles << QStringLiteral("talk");
        styles << QStringLiteral("event-slideshow") << QStringLiteral("product-ad") << QStringLiteral("social-ad");
        const int at = int(styles.indexOf(m_lastAutoStyle));
        r.style = styles.value((at + 1) % styles.size());
        r.targetSeconds = r.sceneSeconds = 0;
        return rebuild(tr("Another style"));
    }
    }
    return {};
}

QHash<QString, SpeechWords> MainWindow::listenToClips(const QStringList& mediaIds, bool* cancelled)
{
    QHash<QString, SpeechWords> out;
    const QString model = configuredModel(m_settings, QStringLiteral("subtitles"));
    if (model.isEmpty() || !ai().available())
        return out;
    const QDir cacheDir(QDir(m_settings.folder(Folder::Cache)).filePath(QStringLiteral("speech")));
    QDir().mkpath(cacheDir.path());
    struct Job {
        QString id, path, cacheFile;
        Flicks duration = 0;
        SpeechWords words;
        bool done = false;
    };
    QVector<Job> jobs;
    for (const QString& id : mediaIds) {
        const MediaItem* m = m_project->findMedia(id);
        if (!m || m->missing || m->type != MediaType::Video || !m->info.hasAudio)
            continue;
        const QFileInfo fi(m->path);
        const QString key = QStringLiteral("%1|%2|%3|%4").arg(fi.absoluteFilePath()).arg(fi.size())
                                .arg(fi.lastModified().toMSecsSinceEpoch()).arg(QFileInfo(model).fileName() + QFileInfo(model).dir().dirName());
        Job j{id, m->path, cacheDir.filePath(QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex()) +
                                             QStringLiteral(".json")),
              m->info.duration};
        QFile f(j.cacheFile);
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            if (o.value("version").toInt() == 4) { // 4: the language is chosen first
                j.words = speechFromJson(o.value("words").toArray());
                j.done = true;
            }
        }
        jobs.push_back(j);
    }
    int todo = 0;
    for (const Job& j : jobs)
        todo += !j.done;
    if (todo > 0) {
        const auto freeModels = qScopeGuard([this] { releaseAiModels(); });
        // Whisper works on 30 s blocks, so short clips are joined into one
        // recording (1 s of silence between them) and heard in one go.
        const bool ok = runBusy(tr("Listening to what people say (%n clip(s))…", nullptr, todo), 100,
                                [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
            struct Part { int job; std::size_t offset, length; QVector<std::pair<Flicks, Flicks>> quiet; };
            constexpr std::size_t kRate = 16000, kGap = 16000, kMaxBatch = 16000 * 600; // <= 10 min per run
            std::vector<float> batch;
            QVector<Part> parts;
            auto hear = [&]() {
                if (parts.isEmpty())
                    return true;
                // AI chooses how to listen. The fast model finds the language
                // (one look at the first 30 s). Clear English: the fast model
                // listens. Anything else (another language, a strong accent,
                // unsure): the big model, which is much better there, finds
                // the language again and listens. Told the language when it is
                // sure, so the words cannot drift into other scripts.
                const std::vector<float> first(batch.begin(), batch.begin() + std::min<std::size_t>(batch.size(), kRate * 30));
                const AiService::Transcript probe = ai().transcribe(model, first, QStringLiteral("detect"), {}, &cancel, 0);
                if (probe.cancelled || cancel)
                    return false;
                QString language = probe.language;
                double sure = probe.languageSure;
                QString use = model;
                const QString big = m_settings.aiModelPath(QStringLiteral("whisper-large-turbo"));
                if (!(language == QLatin1String("en") && sure >= 0.7) && QFileInfo(big).isFile() && big != model) {
                    use = big;
                    const AiService::Transcript again = ai().transcribe(big, first, QStringLiteral("detect"), {}, &cancel, 0);
                    if (again.cancelled || cancel)
                        return false;
                    if (again.ok && !again.language.isEmpty()) {
                        language = again.language;
                        sure = again.languageSure;
                    }
                }
                if (language.isEmpty() || sure < 0.5)
                    language = QStringLiteral("auto");
                qInfo().noquote() << QStringLiteral("Auto Edit speech: language %1 (%2 % sure), model %3")
                                         .arg(language).arg(int(std::lround(sure * 100))).arg(QFileInfo(use).dir().dirName());
                const AiService::Transcript t =
                    ai().transcribe(use, batch, language, [&](int p) { done = std::min(99, p); }, &cancel, 1);
                if (t.cancelled || cancel)
                    return false;
                if (!t.ok)
                    qWarning().noquote() << "Auto Edit speech:" << t.error;
                for (const Part& part : parts) {
                    const Flicks from = Flicks(part.offset) * kFlicksPerSecond / Flicks(kRate);
                    const Flicks to = Flicks(part.offset + part.length) * kFlicksPerSecond / Flicks(kRate);
                    QVector<SubtitleSegment> mine;
                    for (const SubtitleSegment& seg : t.segments)
                        if ((seg.start + seg.end) / 2 >= from && (seg.start + seg.end) / 2 < to)
                            mine.push_back({std::max<Flicks>(0, seg.start - from), std::min(to, seg.end) - from, seg.text});
                    Job& j = jobs[part.job];
                    j.words = wordsFromSegments(mine);
                    alignWordsToPauses(j.words, part.quiet);
                }
                batch.clear();
                parts.clear();
                return true;
            };
            for (int i = 0; i < jobs.size() && !cancel; ++i) {
                Job& j = jobs[i];
                if (j.done)
                    continue;
                // Only clips with something like speech go to Whisper.
                Flicks spoken = 0;
                for (const auto& [a, b] : detectSpeech(j.path, 0, j.duration, &cancel))
                    spoken += b - a;
                if (spoken < kFlicksPerSecond)
                    continue;
                const std::vector<float> audio = extractSpeechAudio(j.path, 0, j.duration, &cancel);
                if (audio.empty())
                    continue;
                if (!parts.isEmpty() && batch.size() + audio.size() > kMaxBatch && !hear())
                    break;
                // Short silences too (80 ms): fast talkers barely pause between sentences.
                parts.push_back({i, batch.size(), audio.size(), quietParts(audio, kFlicksPerSecond * 8 / 100)});
                batch.insert(batch.end(), audio.begin(), audio.end());
                batch.insert(batch.end(), kGap, 0.0f);
            }
            if (!cancel)
                hear();
            if (cancel)
                return;
            for (Job& j : jobs) {
                if (j.done)
                    continue;
                j.done = true;
                QFile f(j.cacheFile);
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    f.write(QJsonDocument(QJsonObject{{"version", 4}, {"words", speechToJson(j.words)}}).toJson(QJsonDocument::Compact));
            }
            done = 100;
        });
        if (!ok) {
            if (cancelled)
                *cancelled = true;
            return out;
        }
    }
    for (const Job& j : jobs)
        if (j.words.size() >= 2) {
            out.insert(j.id, j.words);
            qInfo().noquote() << QStringLiteral("Auto Edit speech: %1 words in %2").arg(j.words.size()).arg(QFileInfo(j.path).fileName());
        }
    return out;
}

int MainWindow::addSpeechCaptions(const QHash<QString, SpeechWords>& speech)
{
    if (!m_project || speech.isEmpty())
        return 0;
    // Sound clips under the pictures that are kept: their words, in timeline time.
    QVector<SubtitleSegment> lines;
    for (const Track& t : m_project->timeline()->tracks()) {
        if (t.type != TrackType::Audio)
            continue;
        for (const Clip& c : t.clips) {
            const auto w = speech.constFind(c.mediaId);
            if (w == speech.constEnd() || !c.enabled)
                continue;
            const Flicks from = c.sourceIn, to = c.sourceIn + c.sourceSpan();
            SpeechWords inClip;
            for (const SpokenWord& word : *w)
                if (word.end > from && word.start < to) {
                    SpokenWord tw = word;
                    tw.start = std::clamp(c.timelineTime(std::max(word.start, from)), c.start, c.end());
                    tw.end = std::clamp(c.timelineTime(std::min(word.end, to)), c.start, c.end());
                    if (tw.end > tw.start)
                        inClip << tw;
                }
            for (SubtitleSegment s : captionLines(inClip)) {
                s.end = std::min(s.end, c.end()); // never past the clip
                lines << s;
            }
        }
    }
    std::sort(lines.begin(), lines.end(), [](const SubtitleSegment& a, const SubtitleSegment& b) { return a.start < b.start; });
    for (int i = 0; i + 1 < lines.size(); ++i)
        lines[i].end = std::min(lines[i].end, lines[i + 1].start);
    lines.erase(std::remove_if(lines.begin(), lines.end(), [](const SubtitleSegment& s) { return s.end - s.start < kFlicksPerSecond / 5; }),
                lines.end());
    if (lines.isEmpty())
        return 0;
    const QSize canvas(m_project->settings().width, m_project->settings().height);
    QVector<Clip> clips;
    for (const SubtitleSegment& s : lines)
        clips.push_back(subtitleClip(s, canvas));
    timeline_ops::addTrackWithClips(*m_project, tr("Captions"), clips);
    return int(lines.size());
}

void MainWindow::showAutoEditing(const AutoEditRequest& r, const TemplateDef& tpl, const QString& why, const QStringList& ids)
{
    TimelineWidget* tl = m_timelinePanel->timeline();
    const QVector<Track> finished = m_project->timeline()->tracks();
    const QVector<EditAction> actions = replayEdit(finished, *m_project, m_createReport.bpm);
    if (actions.isEmpty())
        return;
    auto firstUse = [&](const QString& mediaId) -> const Clip* {
        for (const Track& t : finished)
            if (t.type == TrackType::Video)
                for (const Clip& c : t.clips)
                    if (c.kind == ClipKind::Media && c.mediaId == mediaId)
                        return &c;
        return nullptr;
    };
    QVector<ShowStep> steps;
    // 1. Every clip is checked.
    for (const QString& id : ids) {
        const MediaItem* m = m_project->findMedia(id);
        if (!m)
            continue;
        ShowStep s;
        s.kind = ShowStep::Kind::Card;
        s.phase = 0;
        s.title = tr("Checking \u201C%1\u201D").arg(m->displayName());
        s.picture = m_thumbs->getOrCreate(*m);
        s.lines = clipNotes(m_createReport.moments.value(id), m->type == MediaType::Video, firstUse(id),
                            m_createReport.leftOut.value(id), m_createReport.roles.value(id),
                            int(m_autoSpeech.value(id).size()));
        s.seconds = (0.7 + 0.32 * s.lines.size()) * std::clamp(8.0 / std::max<qsizetype>(1, ids.size()), 0.35, 1.0);
        steps << s;
    }
    // 2. The choices.
    {
        ShowStep s;
        s.kind = ShowStep::Kind::Choice;
        s.phase = 1;
        s.title = tr("Choosing how to edit");
        const ProjectSettings ps = m_project->settings();
        s.lines << tr("• Style: %1, because %2").arg(tpl.name, why);
        if (!m_talkLines.isEmpty()) {
            s.lines << tr("✓ Split the talk into sentences; %1").arg(m_talkLines.value(0));
            if (m_talkLines.size() > 1)
                s.lines << tr("✗ Left out %1").arg(m_talkLines.value(1));
            s.lines << tr("• Same order as spoken; cuts only between sentences");
        }
        s.lines << tr("• Format: %1 × %2 %3").arg(ps.width).arg(ps.height).arg(ps.height > ps.width ? tr("(vertical)") : tr("(landscape)"));
        QStringList roles;
        QVector<const Clip*> used;
        for (const Track& t : finished)
            if (t.type == TrackType::Video)
                for (const Clip& c : t.clips)
                    if (c.kind == ClipKind::Media)
                        used << &c;
        std::sort(used.begin(), used.end(), [](const Clip* a, const Clip* b) { return a->start < b->start; });
        for (const Clip* c : used)
            if (const QString role = m_createReport.roles.value(c->mediaId); !role.isEmpty() && (roles.isEmpty() || roles.last() != role))
                roles << role;
        if (m_talkLines.isEmpty()) {
            if (!m_createReport.storyWhy.isEmpty())
                s.lines << tr("• Story by the AI: %1").arg(m_createReport.storyWhy);
            if (roles.size() > 1)
                s.lines << tr("• Story: %1").arg(roles.mid(0, 6).join(QStringLiteral(" → ")));
            else
                s.lines << tr("• Order: best clips first, no repeats");
        }
        if (!m_createReport.leftOut.isEmpty())
            s.lines << (m_createReport.storyWhy.isEmpty() ? tr("✗ Left out: %n clip(s) (bad or duplicate)", nullptr, int(m_createReport.leftOut.size()))
                                                       : tr("✗ Left out: %n clip(s) (bad, duplicate or not needed for the story)", nullptr, int(m_createReport.leftOut.size())));
        int speaking = 0;
        for (const QString& id : ids)
            speaking += m_autoSpeech.value(id).size() >= 2;
        if (speaking > 0)
            s.lines << tr("✓ Speech in %n clip(s): voices kept, cuts only in pauses", nullptr, speaking);
        if (m_createReport.bpm > 0)
            s.lines << tr("♪ Music at %1 BPM: every cut on the beat").arg(m_createReport.bpm, 0, 'f', 0);
        if (speaking > 0 && (m_createReport.bpm > 0 || (!m_talkLines.isEmpty() && !r.music.isEmpty())))
            s.lines << tr("♪ Music lowered while people speak");
        else if (r.music.isEmpty() && m_talkLines.isEmpty())
            s.lines << tr("• No music: even scene lengths");
        s.lines << (m_talkLines.isEmpty() ? tr("• Transitions, titles and colour from the style")
                                          : tr("• Other clips shown over the talk while the voice goes on"));
        s.seconds = 0.9 + 0.5 * s.lines.size();
        steps << s;
    }
    // 3. The edit, on the real timeline: every clip its own step (quicker
    //    when there are many), the timeline scrolls with the cursor.
    const double pace = std::clamp(16.0 / std::max<qsizetype>(1, actions.size()), 0.3, 1.0);
    int sentence = 0;
    for (const EditAction& a : actions) {
        ShowStep s;
        s.kind = ShowStep::Kind::Edit;
        s.phase = 2;
        s.title = a.caption;
        if (a.kind == EditAction::Kind::Clip && !m_talkText.isEmpty()) {
            if (const auto said = m_talkText.constFind(a.clipId); said != m_talkText.constEnd()) {
                QString text = said->simplified();
                if (text.size() > 70)
                    text = text.left(67).trimmed() + QStringLiteral("…");
                s.title = tr("Sentence %1: \u201C%2\u201D").arg(++sentence).arg(text);
            } else if (const Clip* c = m_project->timeline()->findClip(a.clipId)) {
                const MediaItem* m = m_project->findMedia(c->mediaId);
                s.title = tr("Cut-away: %1 (the voice goes on)").arg(m ? m->displayName() : QString());
            }
        }
        const bool drag = a.kind == EditAction::Kind::Clip || a.kind == EditAction::Kind::Music;
        s.seconds = (drag ? 1.5 : 1.15) * pace;
        const QString trackId = a.trackId;
        const Flicks st = a.start, en = a.end;
        const bool atEdge = a.kind == EditAction::Kind::Transition;
        s.to = [this, tl, trackId, st, en, atEdge] {
            if (!tl->isVisible())
                return rect().center();
            QRect area = tl->areaFor(trackId, st, en);
            const int left = TimelineWidget::kHeaderWidth + 8, right = tl->width() - 8;
            if (!area.isEmpty() && (area.left() < left || area.left() > right - 40)) {
                tl->setScrollTime(std::max<Flicks>(0, st - tl->visibleDuration() / 3)); // follow the edit
                area = tl->areaFor(trackId, st, en);
            }
            if (area.isEmpty())
                return rect().center();
            QPoint p = atEdge ? QPoint(area.left() + 4, area.center().y()) : area.center();
            p.setX(std::clamp(p.x(), left, std::max(left, right)));
            return tl->mapTo(this, p);
        };
        QString mediaId;
        if (const Clip* c = m_project->timeline()->findClip(a.clipId))
            mediaId = c->mediaId;
        if (drag && m_library && m_library->isVisible())
            s.from = [this, mediaId] {
                const QRect tile = m_library->itemRect(mediaId); // the clip's own picture
                if (!tile.isEmpty())
                    return m_library->mapTo(this, tile.center());
                return m_library->mapTo(this, QPoint(m_library->width() / 2, std::min(110, m_library->height() / 2)));
            };
        if (a.kind == EditAction::Kind::Clip)
            if (const MediaItem* m = m_project->findMedia(mediaId))
                s.picture = m_thumbs->getOrCreate(*m);
        const QVector<Track> after = a.after;
        const Flicks len = en - st;
        const Flicks seekTo = a.kind == EditAction::Kind::Title ? st + std::min<Flicks>(len / 2, Flicks(1.5 * kFlicksPerSecond))
                              : atEdge                          ? st + std::min<Flicks>(len / 4, kFlicksPerSecond / 4)
                                                                : st + len / 3;
        s.apply = [this, after, seekTo] {
            m_project->timeline()->setTracks(after);
            m_contextTimer.stop();
            rebuildRenderContext();
            m_engine->seek(seekTo);
        };
        steps << s;
    }
    // 4. Done.
    {
        ShowStep s;
        s.kind = ShowStep::Kind::Done;
        s.phase = 3;
        s.title = tr("Done! Your video is ready");
        int clips = 0;
        for (const Track& t : finished)
            if (t.type == TrackType::Video)
                for (const Clip& c : t.clips)
                    clips += c.kind == ClipKind::Media;
        s.lines << tr("✓ %1 s, %n clip(s)", nullptr, clips).arg(time::toSeconds(m_project->timeline()->duration()), 0, 'f', 1);
        s.lines << tr("• Playing it now. Everything can still be changed on the timeline.");
        for (const QString& n : m_createReport.notes.mid(0, 3))
            s.lines << QStringLiteral("✗ ") + n;
        s.seconds = 2.2;
        steps << s;
    }
    m_lastShowSteps = int(steps.size());

    // Start from an empty timeline (same tracks).
    m_engine->pause();
    QVector<Track> empty = finished;
    for (Track& t : empty)
        t.clips.clear();
    m_project->timeline()->setTracks(empty);
    m_contextTimer.stop();
    rebuildRenderContext();
    m_engine->seek(0);
    // The whole finished video in view; long ones zoomed so clips stay big
    // enough to follow (about 40 s in view, the timeline scrolls along).
    {
        const double lane = double(std::max(200, tl->width() - TimelineWidget::kHeaderWidth - 20));
        Flicks end = 0;
        for (const Track& t : finished)
            for (const Clip& c : t.clips)
                end = std::max(end, c.end());
        const double total = std::max(1.0, time::toSeconds(end));
        tl->setPixelsPerSecond(std::max(lane / total, lane / 40.0), TimelineWidget::kHeaderWidth);
        tl->setScrollTime(0);
    }
    auto cardArea = [this] {
        QWidget* mon = m_monitorTabs;
        if (!mon || !mon->isVisible())
            return rect();
        return QRect(mon->mapTo(this, QPoint(0, 0)), mon->size());
    };
    AutoEditShow show(this, steps, cardArea, m_autoShowSpeed);
    show.run([&] {
        m_project->timeline()->setTracks(finished); // always the complete edit (also after Skip)
        m_contextTimer.stop();
        rebuildRenderContext();
        tl->zoomToFit();
        m_engine->seek(0);
    });
}

bool MainWindow::createFromTemplate(const TemplateRequest& req)
{
    m_createReport = {};
    // 0. Destination.
    const bool fresh = req.newProject || !m_project;
    if (!fresh && m_interactive && m_project->timeline()->duration() > 0) {
        const auto answer = QMessageBox::question(
            this, tr("Replace Timeline?"),
            tr("The generated video replaces the current timeline. You can get the old one back with Undo (Ctrl+Z).\n\nContinue?"));
        if (answer != QMessageBox::Yes)
            return false;
    }
    if (fresh) {
        ProjectSettings ps;
        ps.name = req.projectName;
        ps.width = req.canvas.width();
        ps.height = req.canvas.height();
        ps.frameRate = req.fps;
        if (!newProject(ps, NewProjectDialog::uniqueFilePath(m_settings.folder(Folder::Projects), req.projectName)))
            return false;
    }
    Project& project = *m_project;

    // 1. Media: reuse library items, import the rest in the background.
    QStringList wanted;
    for (const QString& f : req.files)
        wanted << f;
    for (const QStringList& l : req.fileLists)
        wanted << l;
    QStringList toImport;
    QSet<QString> keys;
    for (const QString& f : wanted) {
        const QString key = mediaPathKey(f);
        if (!keys.contains(key) && !project.findMediaByPath(f)) {
            keys.insert(key);
            toImport << f;
        }
    }
    QStringList failed;
    if (!toImport.isEmpty()) {
        QVector<ImportOutcome> outcomes(toImport.size());
        ThumbnailCache* thumbs = m_thumbs;
        const int threads = std::max(1, m_settings.importThreads());
        const bool ok = runBusy(tr("Importing %n file(s)…", nullptr, int(toImport.size())), int(toImport.size()),
                                [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
                                    QThreadPool pool;
                                    pool.setMaxThreadCount(threads);
                                    QVector<int> idx(toImport.size());
                                    std::iota(idx.begin(), idx.end(), 0);
                                    QtConcurrent::blockingMap(&pool, idx, [&](int i) {
                                        if (!cancel)
                                            outcomes[i] = MediaImporter::importOne(toImport[i], thumbs);
                                        ++done;
                                    });
                                });
        if (!ok) {
            statusBar()->showMessage(tr("Video creation cancelled."), 5000);
            return false;
        }
        QVector<MediaItem> added;
        for (int i = 0; i < outcomes.size(); ++i) {
            if (!outcomes[i].error.isEmpty() || outcomes[i].item.id.isEmpty())
                failed << QStringLiteral("%1: %2").arg(QFileInfo(toImport[i]).fileName(),
                                                      outcomes[i].error.isEmpty() ? tr("not imported") : outcomes[i].error);
            else if (!project.findMediaByPath(outcomes[i].item.path))
                added.push_back(outcomes[i].item);
        }
        if (!added.isEmpty())
            project.undoStack()->push(std::make_unique<AddMediaCommand>(&project, added));
    }
    auto idFor = [&](const QString& path) {
        const MediaItem* m = project.findMediaByPath(path);
        return m ? m->id : QString();
    };

    // 2. Generator input.
    GeneratorInput in;
    in.texts = req.texts;
    in.colours = req.colours;
    in.beatSync = req.beatSync;
    in.sceneSeconds = req.sceneSeconds;
    for (auto it = req.speech.cbegin(); it != req.speech.cend(); ++it)
        if (const QString id = idFor(it.key()); !id.isEmpty())
            in.speech[id] = it.value();
    for (const QString& f : req.keepSound)
        if (const QString id = idFor(f); !id.isEmpty())
            in.keepSound.insert(id);
    in.look = req.look;
    for (auto it = req.files.cbegin(); it != req.files.cend(); ++it)
        if (const QString id = idFor(it.value()); !id.isEmpty())
            in.media[it.key()] = id;
    for (auto it = req.fileLists.cbegin(); it != req.fileLists.cend(); ++it) {
        QStringList ids;
        for (const QString& f : it.value())
            if (const QString id = idFor(f); !id.isEmpty())
                ids << id;
        in.lists[it.key()] = ids;
    }

    // 2b. Smart clip choice: best moments of each video, smart order.
    QStringList smartNotes;
    const bool lookFor = !req.lookFor.trimmed().isEmpty();
    if (req.bestMoments || req.smartOrder || lookFor || req.storyOrder || req.preferPeople) {
        QStringList ids;
        for (const QString& id : in.media)
            ids << id;
        for (const QStringList& l : in.lists)
            ids << l;
        bool cancelled = false;
        QHash<QString, ClipAnalysis> moments =
            analyseClips(ids, req.smartOrder || lookFor || req.storyOrder || req.preferPeople, &cancelled, lookFor);
        if (cancelled) {
            statusBar()->showMessage(tr("Video creation cancelled."), 5000);
            return false;
        }
        if (lookFor && !applyLookFor(moments, req.lookFor))
            smartNotes << tr("\"Look for\" needs the CLIP model (Tools → AI Model Manager); clips were chosen by picture quality.");
        else if (lookFor)
            qInfo().noquote() << "Look for:" << req.lookFor;
        if (req.preferPeople) {
            bool anyFaces = false;
            for (ClipAnalysis& a : moments) {
                anyFaces = anyFaces || a.facesDone;
                applyPeople(a);
            }
            if (!anyFaces)
                smartNotes << tr("\"Prefer people\" needs the face model (Tools → AI Model Manager).");
        }
        if (req.bestMoments || lookFor || req.preferPeople || req.storyOrder)
            in.moments = moments;
        m_createReport.moments = moments;
        if (req.smartOrder || req.storyOrder)
            for (auto it = in.lists.begin(); it != in.lists.end(); ++it) {
                SmartOrderOptions opt;
                opt.reorder = !req.storyOrder; // the story decides the order
                opt.skipDuplicates = opt.skipBad = req.smartOrder;
                const SmartOrderResult so = smartOrder(it.value(), moments, opt);
                it.value() = so.ids;
                for (int i = 0; i < so.skipped.size(); ++i)
                    if (const MediaItem* m = project.findMedia(so.skipped[i]))
                        smartNotes << tr("Left out \"%1\": %2").arg(m->displayName(), so.reasons.value(i));
                for (int i = 0; i < so.skipped.size(); ++i)
                    m_createReport.leftOut[so.skipped[i]] = so.reasons.value(i);
                if (!req.storyOrder)
                    continue;
                StoryPlan plan;
                // The story planned with the look (Auto Edit), or asked now.
                StoryChoice byBrain;
                if (req.brainStory) {
                    byBrain = storyFor(m_plannedStory.story, m_plannedStory.ids, it.value());
                    if (!byBrain.valid)
                        byBrain = brainStory(it.value(), moments, req.tpl.id + QLatin1Char(' ') + req.tpl.category, req.storyTitle);
                }
                if (byBrain.valid) {
                    // The brain's story: its order, key clips longer, clips
                    // that add nothing left out.
                    const QStringList given = it.value();
                    for (const StoryChoice::Item& item : byBrain.items)
                        plan.clips.push_back({given[item.clip], item.role,
                                              item.key ? 1.4 : item.role == StoryRole::Detail ? 0.85 : 1.0});
                    for (int i : byBrain.skipped)
                        if (const MediaItem* m = project.findMedia(given[i])) {
                            const QString why = tr("the story is better without it (AI)");
                            smartNotes << tr("Left out \"%1\": %2").arg(m->displayName(), why);
                            m_createReport.leftOut[given[i]] = why;
                        }
                    m_createReport.storyWhy = byBrain.why;
                    qInfo().noquote() << "Story by the brain:" << byBrain.why;
                } else {
                    plan = planClipStory(it.value(), moments, req.tpl.category);
                }
                QStringList order = plan.ids();
                if (m_interactive && req.askStory && order.size() > 1) {
                    QVector<std::pair<QString, QString>> rows;
                    for (const StoryClip& sc : plan.clips)
                        if (const MediaItem* m = project.findMedia(sc.id))
                            rows.push_back({sc.id, QStringLiteral("%1 — %2").arg(storyRoleName(sc.role), m->displayName())});
                    StoryDialog dlg(rows, this);
                    enableDarkTitleBar(&dlg);
                    if (dlg.exec() != QDialog::Accepted) {
                        statusBar()->showMessage(tr("Video creation cancelled."), 5000);
                        return false;
                    }
                    order = dlg.order();
                }
                it.value() = order;
                const QHash<QString, double> w = plan.weights();
                for (auto wi = w.cbegin(); wi != w.cend(); ++wi)
                    in.sceneWeights.insert(wi.key(), wi.value());
                for (const StoryClip& sc : plan.clips) {
                    qInfo().noquote() << "Story:" << storyRoleName(sc.role) << sc.id << sc.importance;
                    m_createReport.roles[sc.id] = storyRoleName(sc.role);
                }
            }
    }

    // 3. Music analysis (cached on disk after the first time).
    const BeatInfo* beats = nullptr;
    for (const TemplateSlot& s : req.tpl.inputs) {
        if (s.type != TemplateSlot::Type::Audio || !in.media.contains(s.id))
            continue;
        const MediaItem* m = project.findMedia(in.media.value(s.id));
        if (!m || !m->info.hasAudio)
            continue;
        if (!beatsFor(*m) && req.beatSync) {
            BeatInfo result;
            BeatCache* cache = m_beatCache.get();
            const MediaItem item = *m;
            const bool ok = runBusy(tr("Finding the beat of \"%1\"…").arg(item.displayName()), 1,
                                    [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
                                        result = cache->get(item, &cancel);
                                        done = 1;
                                    });
            if (!ok) {
                statusBar()->showMessage(tr("Video creation cancelled."), 5000);
                return false;
            }
            m_beats[item.id] = result;
        }
        beats = beatsFor(*m);
        break;
    }

    // 4. Generate and apply (one undo step).
    QElapsedTimer timer;
    timer.start();
    const GeneratorResult r = generateVideo(req.tpl, in, project, beats);
    if (!r.ok) {
        QString text = r.error;
        if (!failed.isEmpty())
            text += tr("\n\nThese files could not be imported:\n%1").arg(failed.mid(0, 10).join(QLatin1Char('\n')));
        warn(tr("Cannot Create Video"), text);
        return false;
    }
    applyGenerated(project, req.tpl, r);
    qInfo().noquote() << QStringLiteral("Template \"%1\": %2 scenes, %3 s, %4 BPM, built in %5 ms")
                             .arg(req.tpl.name)
                             .arg(r.scenes)
                             .arg(time::toSeconds(r.duration), 0, 'f', 2)
                             .arg(r.bpm, 0, 'f', 1)
                             .arg(timer.elapsed());

    showWorkspace();
    // Rebuild now (not on the coalescing timer): the engine must know the new
    // duration before seeking / playing.
    m_contextTimer.stop();
    rebuildRenderContext();
    m_timelinePanel->timeline()->zoomToFit();
    m_engine->seek(0);
    for (const QString& n : smartNotes)
        qInfo().noquote() << "Smart order:" << n;
    QString summary = tr("Created \"%1\": %2 s").arg(req.tpl.name).arg(time::toSeconds(r.duration), 0, 'f', 1);
    if (!smartNotes.isEmpty())
        summary += tr(", %n clip(s) left out", nullptr, int(smartNotes.size()));
    if (r.scenes > 0)
        summary += tr(", %n scene(s)", nullptr, r.scenes);
    if (r.bpm > 0)
        summary += tr(", cut to %1 BPM").arg(r.bpm, 0, 'f', 0);
    summary += tr(". Everything is editable on the timeline.");
    statusBar()->showMessage(summary, 10000);

    QStringList notes = r.warnings;
    for (const QString& f : failed)
        notes << tr("Not imported: %1").arg(f);
    m_createReport.bpm = r.bpm;
    m_createReport.notes = notes;
    if (!notes.isEmpty() && !req.autoMode)
        info(tr("Video Created — Notes"), summary + QStringLiteral("\n\n• ") + notes.join(QStringLiteral("\n• ")));
    if (m_interactive && !req.autoMode)
        m_engine->play();
    return true;
}

// ================================================================ export
void MainWindow::onExport()
{
    if (!m_project)
        return;
    m_engine->pause();
    const RenderContextPtr ctx = buildRenderContext(*m_project, {}, false);
    if (ctx->timeline.duration <= 0) {
        info(tr("Export Video"), tr("The timeline is empty. Add some clips first."));
        return;
    }
    std::pair<Flicks, Flicks> selection{0, 0};
    for (const QString& id : m_timelinePanel->timeline()->selectedClips())
        if (const Clip* c = m_project->timeline()->findClip(id)) {
            selection.first = selection.second > selection.first ? std::min(selection.first, c->start) : c->start;
            selection.second = std::max(selection.second, c->end());
        }
    ExportDialog dlg(ctx, m_project->settings().name, m_settings, m_renderQueue->benchmark(), this, selection);
    enableDarkTitleBar(&dlg);
    if (dlg.exec() != QDialog::Accepted)
        return;
    m_renderQueue->add(dlg.jobName(), ctx, dlg.exportSettings());
    m_queueDock->show();
    m_queueDock->raise();
}

int MainWindow::queueExport(const ExportSettings& settings, const QString& name)
{
    if (!m_project)
        return -1;
    return m_renderQueue->add(name, buildRenderContext(*m_project, {}, false), settings);
}

void MainWindow::cleanupInterruptedExports()
{
    // Exports only leave "<file>.part" behind if the app was killed or the PC
    // lost power mid-export; nothing else uses these files.
    const QStringList parts = m_settings.exportsInProgress();
    for (const QString& part : parts)
        if (part.endsWith(QLatin1String(".part")) && QFileInfo::exists(part)) {
            if (QFile::remove(part))
                qInfo().noquote() << "Removed an unfinished export left by a crash:" << QDir::toNativeSeparators(part);
            else
                qWarning().noquote() << "Could not remove unfinished export" << QDir::toNativeSeparators(part);
        }
    if (!parts.isEmpty())
        m_settings.setExportsInProgress({});
}

void MainWindow::updateRenderStatus()
{
    for (const RenderQueue::Job& j : m_renderQueue->jobs())
        if (j.status == RenderQueue::Status::Rendering || j.status == RenderQueue::Status::Testing) {
            const int waiting = m_renderQueue->pendingCount() - 1;
            QString text = tr("Exporting %1: %2").arg(j.name, RenderQueue::statusText(j));
            if (waiting > 0)
                text += tr("  (+%n waiting)", nullptr, waiting);
            m_renderLabel->setText(text);
            m_renderLabel->show();
            return;
        }
    m_renderLabel->hide();
}

void MainWindow::onExportFinished(int id)
{
    updateRenderStatus();
    const RenderQueue::Job* j = m_renderQueue->job(id);
    if (!j)
        return;
    if (j->status == RenderQueue::Status::Done) {
        statusBar()->showMessage(tr("Exported %1 (%2 MB in %3 s). Double-click it in the Render Queue to play it.")
                                     .arg(QFileInfo(j->result.path).fileName())
                                     .arg(double(j->result.bytes) / (1 << 20), 0, 'f', 1)
                                     .arg(j->result.seconds, 0, 'f', 1),
                                 12000);
    } else if (j->status == RenderQueue::Status::Failed) {
        warn(tr("Export Failed"), tr("%1 could not be exported.\n\n%2").arg(j->name, j->result.error));
    }
}

// ============================================================ audio studio
namespace {
// Source-time range a clip plays (reversed clips run backwards).
std::pair<Flicks, Flicks> sourceRange(const Clip& c)
{
    const Flicks span = c.sourceSpan();
    return c.reversed ? std::pair{c.sourceIn - span, c.sourceIn} : std::pair{c.sourceIn, c.sourceIn + span};
}
} // namespace

QStringList MainWindow::audioClipsOf(const QStringList& clipIds) const
{
    QStringList out;
    if (!m_project)
        return out;
    const Timeline& tl = *m_project->timeline();
    for (const Track& t : tl.tracks()) {
        if (t.type != TrackType::Audio)
            continue;
        for (const Clip& c : t.clips) {
            bool picked = clipIds.contains(c.id);
            if (!picked && !c.linkId.isEmpty())
                for (const QString& id : clipIds)
                    if (const Clip* o = tl.findClip(id); o && o->linkId == c.linkId)
                        picked = true;
            if (picked && !out.contains(c.id))
                out << c.id;
        }
    }
    return out;
}

int MainWindow::normalizeLoudness(const QStringList& clipIds, double targetLufs)
{
    if (!m_project || clipIds.isEmpty())
        return 0;
    struct Job { QString clipId, path; Flicks start, duration; LoudnessResult result; };
    QVector<Job> jobs;
    for (const QString& id : clipIds) {
        const Clip* c = m_project->timeline()->findClip(id);
        const MediaItem* m = c ? m_project->findMedia(c->mediaId) : nullptr;
        if (!m || m->missing || !m->info.hasAudio)
            continue;
        const auto [a, b] = sourceRange(*c);
        jobs.push_back({id, m->path, a, b - a, {}});
    }
    if (jobs.isEmpty())
        return 0;
    if (!runBusy(tr("Measuring loudness…"), int(jobs.size()), [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
            for (Job& j : jobs) {
                if (cancel)
                    return;
                j.result = measureFileLoudness(j.path, j.start, j.duration, &cancel);
                ++done;
            }
        }))
        return 0;
    QHash<QString, double> delta;
    for (const Job& j : jobs)
        if (j.result.ok) {
            delta[j.clipId] = normalizationGainDb(j.result, targetLufs);
            qInfo().noquote() << QStringLiteral("Loudness %1: %2 LUFS, peak %3 dBFS -> %4 dB")
                                     .arg(QFileInfo(j.path).fileName())
                                     .arg(j.result.lufs, 0, 'f', 1)
                                     .arg(j.result.peakDb, 0, 'f', 1)
                                     .arg(delta[j.clipId], 0, 'f', 1);
        }
    // The measurement is of the source; the clip's own volume is replaced
    // (keyframes keep their shape, shifted).
    return timeline_ops::updateClips(*m_project, delta.keys(), [&](Clip& c) {
        Property& p = c.props[prop::Volume];
        const double old = p.animated() ? p.keys.first().value : p.value;
        const double shift = delta.value(c.id) - old;
        p.value += shift;
        for (Keyframe& k : p.keys)
            k.value += shift;
    }, tr("Normalize Loudness"));
}

int MainWindow::duckMusicUnderVoice(const QStringList& musicClipIds, double duckDb)
{
    if (!m_project || musicClipIds.isEmpty())
        return 0;
    struct Voice { QString path; Clip clip; Flicks start, duration; QVector<std::pair<Flicks, Flicks>> ranges; };
    QVector<Voice> voices;
    for (const Track& t : m_project->timeline()->tracks()) {
        if (t.type != TrackType::Audio || t.muted)
            continue;
        for (const Clip& c : t.clips) {
            if (musicClipIds.contains(c.id) || !c.enabled)
                continue;
            const MediaItem* m = m_project->findMedia(c.mediaId);
            if (!m || m->missing || !m->info.hasAudio)
                continue;
            const auto [a, b] = sourceRange(c);
            voices.push_back({m->path, c, a, b - a, {}});
        }
    }
    if (voices.isEmpty())
        return 0;
    if (!runBusy(tr("Finding speech…"), int(voices.size()), [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
            for (Voice& v : voices) {
                if (cancel)
                    return;
                v.ranges = detectSpeech(v.path, v.start, v.duration, &cancel);
                ++done;
            }
        }))
        return 0;
    QVector<std::pair<Flicks, Flicks>> speech; // timeline time
    for (const Voice& v : voices)
        for (const auto& [a, b] : v.ranges) {
            const Flicks ta = v.clip.timelineTime(a), tb = v.clip.timelineTime(b);
            speech.push_back({std::min(ta, tb), std::max(ta, tb)});
        }
    if (speech.isEmpty())
        return 0;
    const int changed = timeline_ops::updateClips(*m_project, musicClipIds, [&](Clip& c) {
        audio::duckClip(c, speech, duckDb, time::fromSeconds(0.25), time::fromSeconds(0.5));
    }, tr("Duck Music Under Voice"));
    return changed > 0 ? int(speech.size()) : 0;
}

// ============================================================ tools & AI
AiService& MainWindow::ai()
{
    if (!m_ai) {
        m_ai = std::make_unique<AiService>();
        // The brain's read instructions are kept (about 70 MB each, the 4 newest).
        m_ai->setChatStateDir(QDir(m_settings.folder(Folder::Cache)).filePath(QStringLiteral("brain-states")));
    }
    return *m_ai;
}

int MainWindow::splitAtSceneChanges(const QStringList& clipIds)
{
    if (!m_project)
        return 0;
    int cuts = 0;
    for (const QString& id : clipIds) {
        QString trackId;
        const Clip* c = m_project->timeline()->findClip(id, &trackId);
        if (!c || m_project->timeline()->track(trackId)->type != TrackType::Video || c->kind != ClipKind::Media)
            continue;
        const MediaItem* m = m_project->findMedia(c->mediaId);
        if (!m || m->missing || m->type != MediaType::Video)
            continue;
        const Clip clip = *c;
        const QString path = m->path;
        const Flicks span = clip.sourceSpan();
        const Flicks from = clip.reversed ? clip.sourceIn - span : clip.sourceIn;
        QVector<Flicks> found;
        if (!runBusy(tr("Finding scene changes in \"%1\"…").arg(m->displayName()), 100,
                     [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
                         found = detectSceneCuts(path, from, span, &cancel, [&](double f) { done = int(f * 100); });
                     }))
            return cuts;
        QVector<Flicks> times;
        const Flicks fd = time::frameDuration(m_project->settings().frameRate);
        for (Flicks src : found) {
            const Flicks t = Flicks(std::llround(double(clip.timelineTime(src)) / double(fd))) * fd; // on a frame
            if (t > clip.start && t < clip.end())
                times << t;
        }
        qInfo().noquote() << QStringLiteral("Scene changes in %1: %2").arg(m->displayName()).arg(times.size());
        cuts += timeline_ops::splitAtTimes(*m_project, {id}, times);
    }
    return cuts;
}

namespace {
Clip subtitleClip(const SubtitleSegment& s, QSize canvas)
{
    TextStyle ts;
    ts.text = s.text;
    // Bolder on vertical videos (watched on a phone).
    const bool vertical = canvas.height() > canvas.width();
    ts.size = captionSize(canvas);
    ts.weight = vertical ? 700 : 600;
    ts.fill = 0xFFFFFFFF;
    ts.stroke = 0xFF000000;
    ts.strokeWidth = ts.size * 0.07;
    ts.in.type = TextAnimation::Type::Fade;
    ts.in.unit = TextAnimation::Unit::Line;
    ts.in.duration = 0.12;
    ts.out = ts.in;
    Clip c;
    c.id = Timeline::newId();
    c.kind = ClipKind::Text;
    c.content = ts.toJson();
    c.content[kSubtitleKey] = true;
    c.start = s.start;
    c.duration = s.end - s.start;
    Property y;
    y.value = captionY(canvas);
    c.props[prop::PosY] = y;
    return c;
}

double captionSize(QSize canvas)
{
    // Lines of up to ~32 characters fit the width; on vertical videos
    // (watched on a phone) a little bigger.
    const bool vertical = canvas.height() > canvas.width();
    return std::max(16.0, vertical ? canvas.width() * 0.06 : std::min(canvas.height() * 0.05, canvas.width() * 0.05));
}

double captionY(QSize canvas)
{
    // Lower third, clear of the edge. Vertical videos (Reels, TikTok,
    // Shorts): at about 70 % of the height, above the app's buttons and text.
    return canvas.height() * (canvas.height() > canvas.width() ? 0.20 : 0.38);
}
} // namespace

int MainWindow::generateSubtitles(const QString& modelPath, const QString& language, const QStringList& clipIds)
{
    const auto freeModels = qScopeGuard([this] { releaseAiModels(); }); // the models take 0.2-2 GB
    if (!m_project)
        return -1;
    if (!ai().available()) {
        warn(tr("Generate Subtitles"), ai().status());
        return -1;
    }
    // What to listen to: the selected clips' own audio, or the whole mix.
    struct Source { QString path; Clip clip; Flicks from, span; };
    QVector<Source> sources;
    for (const QString& id : audioClipsOf(clipIds)) {
        const Clip* c = m_project->timeline()->findClip(id);
        const MediaItem* m = c ? m_project->findMedia(c->mediaId) : nullptr;
        if (c && m && !m->missing && !c->reversed)
            sources.push_back({m->path, *c, c->sourceIn, c->sourceSpan()});
    }
    const RenderContextPtr ctx = buildRenderContext(*m_project, {}, false);
    if (sources.isEmpty() && ctx->timeline.duration <= 0) {
        warn(tr("Generate Subtitles"), tr("There is nothing to listen to on the timeline."));
        return -1;
    }
    QVector<SubtitleSegment> lines;
    QString error;
    const bool ok = runBusy(tr("Listening and writing subtitles (offline)…"), 100,
                            [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
        auto run = [&](const std::vector<float>& audio, const std::function<Flicks(Flicks)>& toTimeline) {
            const AiService::Transcript t = ai().transcribe(modelPath, audio, language, [&](int p) { done = p; }, &cancel);
            if (!t.ok) {
                if (!t.cancelled)
                    error = t.error;
                return false;
            }
            qInfo().noquote() << QStringLiteral("Subtitles: %1 segments, language %2").arg(t.segments.size()).arg(t.language);
            for (SubtitleSegment s : t.segments) {
                s.start = toTimeline(s.start);
                s.end = toTimeline(s.end);
                lines.push_back(s);
            }
            return true;
        };
        if (sources.isEmpty()) {
            AudioMixer mixer;
            const std::int64_t n = flicksToSamples(ctx->timeline.duration);
            std::vector<float> mix(size_t(n) * 2);
            for (std::int64_t i = 0; i < n && !cancel; i += 48000 * 5)
                mixer.mix(*ctx, i, int(std::min<std::int64_t>(48000 * 5, n - i)), mix.data() + 2 * i);
            run(to16kMono(mix.data(), n), [](Flicks t) { return t; });
        } else {
            for (const Source& s : sources) {
                if (cancel)
                    break;
                const std::vector<float> audio = extractSpeechAudio(s.path, s.from, s.span, &cancel);
                if (!run(audio, [&](Flicks t) { return s.clip.timelineTime(s.from + t); }))
                    break;
            }
        }
    });
    if (!ok)
        return -1;
    if (!error.isEmpty()) {
        warn(tr("Generate Subtitles"), error);
        return -1;
    }
    lines = cleanSubtitles(lines, time::fromSeconds(0.7));
    if (lines.isEmpty())
        return 0;
    const QSize canvas(m_project->settings().width, m_project->settings().height);
    QVector<Clip> clips;
    for (const SubtitleSegment& s : lines)
        clips.push_back(subtitleClip(s, canvas));
    timeline_ops::addTrackWithClips(*m_project, tr("Subtitles"), clips);
    return int(lines.size());
}

QString MainWindow::translationFile(const QString& name) const
{
    const QString dir = QDir(AppPaths::dataRoot()).filePath(QStringLiteral("Translation"));
    QDir().mkpath(dir);
    return QDir(dir).filePath(name);
}

int MainWindow::learnTranslationCorrections(TranslationMemory& memory)
{
    if (!m_project)
        return 0;
    int n = 0;
    for (const Track& t : m_project->timeline()->tracks())
        for (const Clip& c : t.clips) {
            const QJsonObject mt = c.content.value(QStringLiteral("mtSource")).toObject();
            if (mt.isEmpty())
                continue;
            const QString now = TextStyle::fromJson(c.content).text.trimmed();
            if (!now.isEmpty() && now != mt.value("machine").toString().trimmed()) {
                memory.add(mt.value("from").toString(), mt.value("to").toString(), mt.value("text").toString(), now, true);
                ++n;
            }
        }
    return n;
}

int MainWindow::translateSubtitles(const QString& modelDir, const QString& from, const QString& to, bool hideOriginal)
{
    const auto freeModels = qScopeGuard([this] { releaseAiModels(); }); // the models take 0.2-2 GB
    if (!m_project)
        return -1;
    // Every subtitle track (tracks holding subtitle lines), in order.
    QVector<Track> tracks = m_project->timeline()->tracks();
    QVector<int> subtitleTracks;
    QStringList lines;
    QVector<double> gaps; // seconds to the next line (sentences may continue)
    // Only original subtitles are translated; an older translation into the
    // same language is hidden (the new one replaces it).
    auto isTranslation = [](const Track& t, QString* lang) {
        for (const Clip& c : t.clips) {
            const QJsonObject mt = c.content.value(QStringLiteral("mtSource")).toObject();
            if (!mt.isEmpty()) {
                if (lang)
                    *lang = mt.value("to").toString();
                return true;
            }
        }
        return false;
    };
    for (Track& t : tracks) {
        QString lang;
        if (isTranslation(t, &lang) && lang == to)
            t.hidden = true;
    }
    for (int i = 0; i < tracks.size(); ++i) {
        bool any = false;
        const Clip* prev = nullptr;
        if (isTranslation(tracks[i], nullptr))
            continue;
        for (const Clip& c : tracks[i].clips)
            if (c.kind == ClipKind::Text && c.content.value(kSubtitleKey).toBool()) {
                if (prev)
                    gaps << time::toSeconds(c.start - prev->end());
                else if (!gaps.isEmpty() || !lines.isEmpty())
                    gaps << 1e9; // another track: never joined
                lines << TextStyle::fromJson(c.content).text;
                prev = &c;
                any = true;
            }
        if (any)
            subtitleTracks << i;
    }
    gaps << 1e9;
    if (lines.isEmpty()) {
        warn(tr("Translate Subtitles"), tr("There are no subtitles on the timeline."));
        return -1;
    }
    // Glossary and memory (with the corrections made to earlier translations).
    Glossary glossary;
    glossary.load(translationFile(QStringLiteral("glossary.json")));
    TranslationMemory memory;
    memory.load(translationFile(QStringLiteral("memory.json")));
    learnTranslationCorrections(memory);
    TranslatedLines result;
    QString error;
    bool cancelled = false;
    if (!runBusy(tr("Translating %n subtitle line(s) (offline)…", nullptr, int(lines.size())), 100,
                 [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
                     result = translateLines(lines, gaps, from, to, glossary, &memory, [&](const QStringList& sentences) {
                         const AiService::Translation t = ai().translate(modelDir, sentences, from, to, [&](int p) { done = p; }, &cancel);
                         cancelled = t.cancelled;
                         if (!t.ok && !t.cancelled)
                             error = t.error;
                         return t.ok ? t.lines : QStringList();
                     });
                 }) ||
        cancelled)
        return -1;
    if (!error.isEmpty() || result.lines.size() != lines.size()) {
        warn(tr("Translate Subtitles"), error.isEmpty() ? tr("The translation failed.") : error);
        return -1;
    }
    memory.save(translationFile(QStringLiteral("memory.json")));
    qInfo().noquote() << QStringLiteral("Translation: %1 lines, %2 from memory, %3 sentences translated")
                             .arg(lines.size()).arg(result.fromMemory).arg(result.machine);
    // New track(s) with the same timing and style; one undo step for everything.
    int k = 0;
    QVector<Track> added;
    for (int i : subtitleTracks) {
        Track t;
        t.id = Timeline::newId();
        t.type = TrackType::Video;
        t.name = tr("Subtitles (%1)").arg(languageName(to));
        for (const Clip& c : tracks[i].clips) {
            if (!(c.kind == ClipKind::Text && c.content.value(kSubtitleKey).toBool()))
                continue;
            Clip n = c;
            n.id = Timeline::newId();
            TextStyle ts = TextStyle::fromJson(c.content);
            const QString source = ts.text;
            ts.text = result.lines[k++];
            QJsonObject content = ts.toJson();
            content[kSubtitleKey] = true;
            // Remembered so a later correction of this line teaches the memory.
            content[QStringLiteral("mtSource")] =
                QJsonObject{{"text", source}, {"from", from}, {"to", to}, {"machine", ts.text}};
            n.content = content;
            if (!ts.text.isEmpty())
                t.clips.push_back(n);
        }
        if (hideOriginal)
            tracks[i].hidden = true;
        added.push_back(t);
    }
    int top = 0;
    for (int i = 0; i < tracks.size(); ++i)
        if (tracks[i].type == TrackType::Video)
            top = i + 1;
    for (int j = 0; j < added.size(); ++j)
        tracks.insert(top + j, added[j]);
    m_project->undoStack()->push(std::make_unique<ReplaceTracksCommand>(
        m_project->timeline(), tr("Translate Subtitles to %1").arg(languageName(to)), tracks));
    return int(lines.size());
}

namespace {
bool writeWav16(const QString& path, const std::vector<float>& samples, int rate)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const quint32 data = quint32(samples.size() * 2);
    auto u32 = [&](quint32 v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](quint16 v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f.write("RIFF");
    u32(36 + data);
    f.write("WAVEfmt ");
    u32(16);
    u16(1); // PCM
    u16(1); // mono
    u32(quint32(rate));
    u32(quint32(rate * 2));
    u16(2);
    u16(16);
    f.write("data");
    u32(data);
    std::vector<qint16> pcm(samples.size());
    for (size_t i = 0; i < samples.size(); ++i)
        pcm[i] = qint16(std::lround(std::clamp(samples[i], -1.0f, 1.0f) * 32767.0f));
    return f.write(reinterpret_cast<const char*>(pcm.data()), qint64(pcm.size() * 2)) == qint64(pcm.size() * 2);
}
} // namespace

QString MainWindow::addVoiceOver(const QString& voiceDir, const QString& text, double speed, Flicks at, bool subtitles)
{
    const auto freeModels = qScopeGuard([this] { releaseAiModels(); }); // the models take 0.2-2 GB
    if (!m_project)
        return {};
    AiService::Speech speech;
    if (!runBusy(tr("Recording the voice-over (offline)…"), 100,
                 [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
                     speech = ai().speak(voiceDir, text, speed, [&](int p) { done = p; }, &cancel);
                 }) ||
        speech.cancelled)
        return {};
    if (!speech.ok) {
        warn(tr("Voice-over"), speech.error);
        return {};
    }
    const QDir outDir(QDir(m_settings.folder(Folder::Projects)).filePath(QStringLiteral("Voice-overs")));
    QDir().mkpath(outDir.path());
    QString out;
    for (int n = 1; out.isEmpty() || QFileInfo::exists(out); ++n)
        out = outDir.filePath(QStringLiteral("%1 voice-over %2.wav").arg(m_project->settings().name).arg(n));
    if (!writeWav16(out, speech.samples, speech.sampleRate)) {
        warn(tr("Voice-over"), tr("Could not save %1").arg(QDir::toNativeSeparators(out)));
        return {};
    }
    const ImportOutcome o = MediaImporter::importOne(out, m_thumbs);
    if (!o.error.isEmpty()) {
        warn(tr("Voice-over"), o.error);
        return {};
    }
    m_project->undoStack()->push(std::make_unique<AddMediaCommand>(m_project.get(), QVector<MediaItem>{o.item}));
    const Flicks fd = time::frameDuration(m_project->settings().frameRate);
    Clip c;
    c.id = Timeline::newId();
    c.kind = ClipKind::Media;
    c.mediaId = o.item.id;
    c.start = Flicks(std::llround(double(std::max<Flicks>(0, at)) / double(fd))) * fd;
    c.duration = o.item.info.duration;
    timeline_ops::addTrackWithClips(*m_project, tr("Voice-over"), {c}, TrackType::Audio);
    if (subtitles && !speech.lines.isEmpty()) {
        const QSize canvas(m_project->settings().width, m_project->settings().height);
        QVector<Clip> clips;
        for (SubtitleSegment s : speech.lines) {
            s.start += c.start;
            s.end += c.start;
            clips.push_back(subtitleClip(s, canvas));
        }
        timeline_ops::addTrackWithClips(*m_project, tr("Subtitles"), clips);
    }
    return c.id;
}

void MainWindow::startBackgroundJob(std::unique_ptr<VideoMatteJob> job)
{
    VideoMatteJob* j = job.get();
    // Status bar: progress + cancel; editing goes on meanwhile.
    j->label = new QLabel(this);
    j->stop = new QToolButton(this);
    j->stop->setText(tr("Cancel"));
    statusBar()->addPermanentWidget(j->label);
    statusBar()->addPermanentWidget(j->stop);
    connect(j->stop, &QToolButton::clicked, this, &MainWindow::cancelVideoMatte);
    auto update = [this, j] {
        j->label->setText((j->portrait ? tr("Animating \"%1\": %2 %") : tr("Removing background of \"%1\": %2 %"))
                              .arg(j->name)
                              .arg(j->progress.load()));
    };
    update();
    connect(&j->ticker, &QTimer::timeout, this, update);
    j->ticker.start(300);
    connect(&j->watcher, &QFutureWatcher<VideoMatteResult>::finished, this, &MainWindow::finishVideoMatte);
    j->watcher.setFuture(j->future);
    m_matte = std::move(job);
}

bool MainWindow::animatePicture(const QString& mediaId, const PortraitOptions& options)
{
    if (!m_project || m_matte || !ai().available())
        return false;
    const MediaItem* m = m_project->findMedia(mediaId);
    const QString portraitModel = configuredModel(m_settings, QStringLiteral("portrait"));
    const QString facesModel = configuredModel(m_settings, QStringLiteral("faces"));
    const QString depthModel = configuredModel(m_settings, QStringLiteral("depth"));
    // A face needs LivePortrait; the background alone needs the depth model.
    const bool faceWanted = options.faceNeeded || options.faceBox.isValid();
    if (!m || m->missing || m->type != MediaType::Image || (faceWanted && portraitModel.isEmpty()) ||
        (!faceWanted && depthModel.isEmpty() && portraitModel.isEmpty()))
        return false;
    const QDir outDir(QDir(m_settings.folder(Folder::Projects)).filePath(QStringLiteral("Animated")));
    QDir().mkpath(outDir.path());
    QString out;
    for (int n = 1; out.isEmpty() || QFileInfo::exists(out); ++n)
        out = outDir.filePath(QStringLiteral("%1 (animated%2).mov")
                                  .arg(QFileInfo(m->path).completeBaseName(), n > 1 ? QStringLiteral(" %1").arg(n) : QString()));
    auto job = std::make_unique<VideoMatteJob>();
    job->portrait = true;
    job->mediaId = m->id;
    job->outPath = out;
    job->name = m->displayName();
    job->project = m_project.get();
    VideoMatteJob* j = job.get();
    const QString path = m->path, dir = portraitModel.isEmpty() ? QString() : QFileInfo(portraitModel).absolutePath();
    PortraitOptions o = options;
    if (o.depthModel == QLatin1String("auto"))
        o.depthModel = depthModel;
    if (portraitModel.isEmpty())
        o.faceNeeded = false; // only the background can move
    AiService* service = &ai();
    const QString faces = portraitModel.isEmpty() ? QString() : facesModel;
    j->future = QtConcurrent::run([service, dir, faces, path, o, out, j] {
        return animatePortrait(*service, dir, faces, path, o, out, [j](int p) { j->progress = p; }, &j->cancel);
    });
    startBackgroundJob(std::move(job));
    qInfo().noquote() << "Animate picture started:" << path << "->" << out;
    return true;
}

void MainWindow::onAnimatePicture(const QString& mediaId)
{
    const MediaItem* m = m_project ? m_project->findMedia(mediaId) : nullptr;
    if (!m)
        return;
    if (m_matte) {
        warn(tr("Animate This Picture"), tr("Another AI job is running. Wait for it to finish, or cancel it in the status bar."));
        return;
    }
    const bool faceModels = !configuredModel(m_settings, QStringLiteral("portrait")).isEmpty() &&
                            !configuredModel(m_settings, QStringLiteral("faces")).isEmpty();
    const bool depthModel = !configuredModel(m_settings, QStringLiteral("depth")).isEmpty();
    if ((!faceModels && !depthModel) || !ai().supportsTensors()) {
        warn(tr("Animate This Picture"),
             tr("This needs the LivePortrait and YuNet models (a face that moves) or the Depth Anything model (a "
                "background that moves), from the AI Extra Pack or Tools → AI Model Manager, and an up-to-date AI plugin."));
        return;
    }
    const QImage picture(m->path);
    if (picture.isNull()) {
        warn(tr("Animate This Picture"), tr("The picture could not be opened."));
        return;
    }
    // Is there a face? (YuNet is quick.)
    bool faceFound = false;
    if (faceModels) {
        const QImage probe = picture.width() > 1280 || picture.height() > 1280
                                 ? picture.scaled(1280, 1280, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                 : picture;
        faceFound = !ai().detectFaces(configuredModel(m_settings, QStringLiteral("faces")), probe, 0.6f).isEmpty();
    }
    QRectF marked;

    QDialog dlg(this);
    dlg.setWindowTitle(tr("Animate This Picture"));
    auto* form = new QFormLayout;
    auto* faceText = new QLabel(&dlg);
    faceText->setWordWrap(true);
    auto* markButton = new QPushButton(&dlg);
    auto* faceRow = new QHBoxLayout;
    faceRow->addWidget(faceText, 1);
    faceRow->addWidget(markButton);
    markButton->setVisible(faceModels);
    auto* length = new QDoubleSpinBox(&dlg);
    length->setRange(2, 30);
    length->setValue(6);
    length->setSuffix(tr(" s"));
    auto* how = new QComboBox(&dlg);
    how->addItem(tr("Gentle (small movement)"));
    how->addItem(tr("Lively (more movement)"));
    auto* background = new QComboBox(&dlg);
    background->addItem(tr("Moves gently in 3D"));
    background->addItem(tr("Stays still"));
    background->setEnabled(depthModel);
    if (!depthModel) {
        background->setCurrentIndex(1);
        background->setToolTip(tr("Needs the Depth Anything model (AI Extra Pack)."));
    }
    auto* voice = new QLineEdit(&dlg);
    voice->setPlaceholderText(tr("None: the mouth stays still"));
    voice->setReadOnly(true);
    auto* choose = new QPushButton(tr("Choose…"), &dlg);
    auto* voiceRow = new QHBoxLayout;
    voiceRow->addWidget(voice, 1);
    voiceRow->addWidget(choose);
    connect(choose, &QPushButton::clicked, &dlg, [&] {
        const QString f = QFileDialog::getOpenFileName(&dlg, tr("Voice"), QString(),
                                                       tr("Sound or video (*.wav *.mp3 *.m4a *.aac *.flac *.ogg *.mp4 *.mov)"));
        if (!f.isEmpty())
            voice->setText(QDir::toNativeSeparators(f));
    });
    form->addRow(tr("Face"), faceRow);
    form->addRow(tr("Length"), length);
    form->addRow(tr("Movement"), how);
    form->addRow(tr("Background"), background);
    form->addRow(tr("Talk with a voice"), voiceRow);
    auto* note = new QLabel(&dlg);
    note->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Animate"));
    auto hasFace = [&] { return faceModels && (faceFound || marked.isValid()); };
    auto update = [&] {
        faceText->setText(!faceModels      ? tr("Only the background can move (the face models are not installed).")
                          : marked.isValid() ? tr("Marked by you ✓")
                          : faceFound        ? tr("Found ✓")
                                             : tr("No face found. For a drawn character, mark the face yourself."));
        markButton->setText(marked.isValid() || faceFound ? tr("Mark It Myself…") : tr("Mark the Face…"));
        voice->setEnabled(hasFace());
        choose->setEnabled(hasFace());
        const bool moving = background->currentIndex() == 0 && depthModel;
        buttons->button(QDialogButtonBox::Ok)->setEnabled(hasFace() || moving);
        const double secs = length->value();
        if (!hasFace())
            note->setText(moving ? tr("The picture comes alive with a gentle 3D camera movement; it loops smoothly. "
                                      "It takes a few seconds.")
                                 : tr("Mark the face, or let the background move."));
        else if (!voice->text().isEmpty())
            note->setText(tr("The mouth moves with the voice (as long as the voice, up to 30 s). About 2 minutes per "
                             "second of voice; you can keep working meanwhile."));
        else
            note->setText(tr("The head moves a little and the eyes blink%1; it loops smoothly. It works on this PC, "
                             "offline, and takes about %2 minutes (you can keep working; Cancel is in the status bar).")
                              .arg(moving ? tr(", and the background moves gently in 3D") : QString())
                              .arg(std::max(1, int(std::lround(secs * 12 * 10 / 60.0)))));
    };
    connect(markButton, &QPushButton::clicked, &dlg, [&] {
        FaceMarkDialog mark(picture, marked, &dlg);
        enableDarkTitleBar(&mark);
        if (mark.exec() == QDialog::Accepted && mark.face().isValid())
            marked = mark.face();
        update();
    });
    connect(length, &QDoubleSpinBox::valueChanged, &dlg, update);
    connect(voice, &QLineEdit::textChanged, &dlg, update);
    connect(background, &QComboBox::currentIndexChanged, &dlg, update);
    update();
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    auto* layout = new QVBoxLayout(&dlg);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(buttons);
    enableDarkTitleBar(&dlg);
    if (dlg.exec() != QDialog::Accepted)
        return;
    PortraitOptions o;
    o.seconds = length->value();
    o.how = how->currentIndex() == 1 ? portrait::Liveliness::Lively : portrait::Liveliness::Gentle;
    o.voicePath = hasFace() ? QDir::fromNativeSeparators(voice->text()) : QString();
    o.faceBox = marked;
    o.faceNeeded = hasFace();
    o.depthModel = background->currentIndex() == 0 && depthModel ? QStringLiteral("auto") : QString();
    if (!animatePicture(mediaId, o))
        warn(tr("Animate This Picture"), tr("It could not start."));
}

bool MainWindow::removeVideoBackground(const QString& clipId, const QString& modelPath, bool people)
{
    if (!m_project || m_matte || !ai().available())
        return false;
    const Clip* c = m_project->timeline()->findClip(clipId);
    const MediaItem* m = c ? m_project->findMedia(c->mediaId) : nullptr;
    if (!c || !m || m->missing || m->type != MediaType::Video)
        return false;
    // The part of the video the clip uses (whole source range when ramped / reversed).
    const Flicks span = c->sourceSpan();
    Flicks from = c->hasSpeedRamp() ? std::min(c->sourceTime(c->start), c->sourceTime(c->end()))
                  : c->reversed     ? c->sourceIn - span
                                    : c->sourceIn;
    from = std::max<Flicks>(0, from);
    const QDir outDir(QDir(m_settings.folder(Folder::Projects)).filePath(QStringLiteral("Cutouts")));
    QDir().mkpath(outDir.path());
    QString out;
    for (int n = 1; out.isEmpty() || QFileInfo::exists(out); ++n)
        out = outDir.filePath(QStringLiteral("%1 (cut-out%2).mov")
                                  .arg(QFileInfo(m->path).completeBaseName(), n > 1 ? QStringLiteral(" %1").arg(n) : QString()));
    auto job = std::make_unique<VideoMatteJob>();
    job->clipId = clipId;
    job->mediaId = m->id;
    job->outPath = out;
    job->name = m->displayName();
    job->from = from;
    job->project = m_project.get();
    VideoMatteJob* j = job.get();
    const QString path = m->path;
    const QSize maxSize(m_project->settings().width, m_project->settings().height);
    AiService* service = &ai();
    j->future = QtConcurrent::run([service, modelPath, path, from, span, out, maxSize, j, people] {
        return matteVideo(*service, modelPath, path, from, span, out, maxSize, [j](int p) { j->progress = p; }, &j->cancel,
                          people);
    });
    startBackgroundJob(std::move(job));
    qInfo().noquote() << "Video background removal started:" << path << "->" << out;
    return true;
}

bool MainWindow::setTrackSound(const QString& trackId, double volumeDb, double pan, double eqLow, double eqMid,
                               double eqHigh)
{
    if (!m_project)
        return false;
    QVector<Track> tracks = m_project->timeline()->tracks();
    for (Track& t : tracks)
        if (t.id == trackId && t.type == TrackType::Audio) {
            t.volumeDb = volumeDb;
            t.pan = pan;
            t.eqLow = eqLow;
            t.eqMid = eqMid;
            t.eqHigh = eqHigh;
            m_project->undoStack()->push(
                std::make_unique<ReplaceTracksCommand>(m_project->timeline(), tr("Track Sound"), tracks));
            return true;
        }
    return false;
}

void MainWindow::onTrackSound(const QString& trackId)
{
    const Track* t = m_project ? m_project->timeline()->track(trackId) : nullptr;
    if (!t)
        return;
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Track Sound: %1").arg(t->name));
    auto* form = new QFormLayout;
    auto spin = [&](double lo, double hi, double v, const QString& suffix) {
        auto* s = new QDoubleSpinBox(&dlg);
        s->setRange(lo, hi);
        s->setDecimals(1);
        s->setSingleStep(0.5);
        s->setValue(v);
        s->setSuffix(suffix);
        return s;
    };
    auto* vol = spin(-60, 12, t->volumeDb, tr(" dB"));
    auto* pan = spin(-100, 100, t->pan, QStringLiteral(" %"));
    auto* low = spin(-15, 15, t->eqLow, tr(" dB"));
    auto* mid = spin(-15, 15, t->eqMid, tr(" dB"));
    auto* high = spin(-15, 15, t->eqHigh, tr(" dB"));
    form->addRow(tr("Volume"), vol);
    form->addRow(tr("Pan (left / right)"), pan);
    form->addRow(tr("Bass"), low);
    form->addRow(tr("Mids"), mid);
    form->addRow(tr("Treble"), high);
    auto* note = new QLabel(tr("Applies to the whole track, after each clip's own volume and EQ."), &dlg);
    note->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Reset, &dlg);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Reset), &QPushButton::clicked, &dlg, [=] {
        for (QDoubleSpinBox* s : {vol, pan, low, mid, high})
            s->setValue(0);
    });
    auto* layout = new QVBoxLayout(&dlg);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(buttons);
    enableDarkTitleBar(&dlg);
    if (dlg.exec() == QDialog::Accepted)
        setTrackSound(trackId, vol->value(), pan->value(), low->value(), mid->value(), high->value());
}

void MainWindow::warmUpAi(const QString& task, const QString& path)
{
    if (path.isEmpty() || !QFileInfo::exists(path) || !ai().available())
        return;
    m_warming << ai().warmUp(task, path);
}

void MainWindow::releaseAiModels()
{
    // A model still loading in the background would stay in memory otherwise.
    for (QFuture<void>& f : m_warming)
        f.waitForFinished();
    m_warming.clear();
    if (m_ai && !m_matte) // a running video job still needs its model
        m_ai->releaseModels();
}

void MainWindow::cancelVideoMatte()
{
    if (m_matte)
        m_matte->cancel = true;
}

bool MainWindow::waitForVideoMatte(int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (m_matte && t.elapsed() < timeoutMs)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    return !m_matte;
}

void MainWindow::finishVideoMatte()
{
    if (!m_matte)
        return;
    std::unique_ptr<VideoMatteJob> j = std::move(m_matte);
    releaseAiModels();
    j->ticker.stop();
    statusBar()->removeWidget(j->label);
    statusBar()->removeWidget(j->stop);
    j->label->deleteLater();
    j->stop->deleteLater();
    const VideoMatteResult r = j->future.result();
    if (j->portrait) {
        if (r.cancelled) {
            statusBar()->showMessage(tr("Animation cancelled."), 5000);
            return;
        }
        if (!r.ok) {
            warn(tr("Animate This Picture"), r.error);
            return;
        }
        if (m_project && m_project.get() == j->project) {
            const ImportOutcome o = MediaImporter::importOne(j->outPath, m_thumbs);
            if (o.error.isEmpty()) {
                m_project->undoStack()->push(std::make_unique<AddMediaCommand>(m_project.get(), QVector<MediaItem>{o.item}));
                statusBar()->showMessage(r.note.isEmpty() ? tr("The animated picture is ready in the Media Library.")
                                                          : tr("The animated picture is ready in the Media Library. %1").arg(r.note),
                                         10000);
                return;
            }
        }
        statusBar()->showMessage(tr("The animated picture is saved in %1").arg(QDir::toNativeSeparators(j->outPath)), 10000);
        return;
    }
    if (r.cancelled) {
        statusBar()->showMessage(tr("Background removal cancelled."), 5000);
        return;
    }
    if (!r.ok) {
        warn(tr("Remove Background"), r.error);
        return;
    }
    if (!m_project || m_project.get() != j->project) {
        statusBar()->showMessage(tr("Background removed: the cut-out is saved in %1").arg(QDir::toNativeSeparators(j->outPath)), 8000);
        return;
    }
    const ImportOutcome o = MediaImporter::importOne(j->outPath, m_thumbs);
    if (!o.error.isEmpty()) {
        warn(tr("Remove Background"), o.error);
        return;
    }
    m_project->undoStack()->push(std::make_unique<AddMediaCommand>(m_project.get(), QVector<MediaItem>{o.item}));
    // The clip now shows the cut-out (which starts at the processed range).
    const Clip* c = m_project->timeline()->findClip(j->clipId);
    if (c && c->mediaId == j->mediaId) {
        const Flicks shift = j->from;
        const QString newMedia = o.item.id;
        timeline_ops::updateClip(*m_project, j->clipId, [&](Clip& cl) {
            cl.mediaId = newMedia;
            cl.sourceIn -= shift;
            for (auto it = cl.props.begin(); it != cl.props.end(); ++it)
                for (Keyframe& k : it->keys)
                    if (it.key() == prop::TimeRemap)
                        k.value -= time::toSeconds(shift);
                    else
                        k.time -= shift;
        }, tr("Remove Video Background"));
        statusBar()->showMessage(tr("Background removed (%n frame(s)). Undo puts the original back.", nullptr, r.frames), 8000);
    } else {
        statusBar()->showMessage(tr("Background removed: the cut-out is in the Media Library."), 8000);
    }
}

bool MainWindow::exportSubtitles(const QString& srtPath)
{
    if (!m_project)
        return false;
    QVector<SubtitleSegment> segs;
    for (const Track& t : m_project->timeline()->tracks())
        for (const Clip& c : t.clips)
            if (c.kind == ClipKind::Text && c.content.value(kSubtitleKey).toBool())
                segs.push_back({c.start, c.end(), TextStyle::fromJson(c.content).text});
    if (segs.isEmpty())
        return false;
    std::sort(segs.begin(), segs.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
    QFile f(srtPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(toSrt(segs).toUtf8());
    return true;
}

int MainWindow::importSubtitles(const QString& srtPath)
{
    QFile f(srtPath);
    if (!m_project || !f.open(QIODevice::ReadOnly))
        return 0;
    const QVector<SubtitleSegment> segs = cleanSubtitles(fromSrt(QString::fromUtf8(f.readAll())), time::fromSeconds(0.3));
    if (segs.isEmpty())
        return 0;
    const QSize canvas(m_project->settings().width, m_project->settings().height);
    QVector<Clip> clips;
    for (const SubtitleSegment& s : segs)
        clips.push_back(subtitleClip(s, canvas));
    timeline_ops::addTrackWithClips(*m_project, tr("Subtitles"), clips);
    return int(segs.size());
}

int MainWindow::removeBackgrounds(const QStringList& mediaIds, const QString& modelPath)
{
    const auto freeModels = qScopeGuard([this] { releaseAiModels(); }); // the models take 0.2-2 GB
    if (!m_project || !ai().available())
        return 0;
    struct Job { QString name, path, out; QString error; };
    QVector<Job> jobs;
    const QDir outDir(QDir(m_settings.folder(Folder::Projects)).filePath(QStringLiteral("Cutouts")));
    QDir().mkpath(outDir.path());
    for (const QString& id : mediaIds) {
        const MediaItem* m = m_project->findMedia(id);
        if (!m || m->missing || m->type != MediaType::Image)
            continue;
        QString out = outDir.filePath(QFileInfo(m->path).completeBaseName() + QStringLiteral(" (cut-out).png"));
        for (int n = 2; QFileInfo::exists(out); ++n)
            out = outDir.filePath(QStringLiteral("%1 (cut-out %2).png").arg(QFileInfo(m->path).completeBaseName()).arg(n));
        jobs.push_back({m->displayName(), m->path, out, {}});
    }
    if (jobs.isEmpty())
        return 0;
    if (!runBusy(tr("Removing backgrounds (offline)…"), int(jobs.size()),
                 [&](std::atomic<int>& done, const std::atomic<bool>& cancel) {
                     for (Job& j : jobs) {
                         if (cancel)
                             return;
                         const QImage cut = ai().removeBackground(modelPath, QImage(j.path), &j.error);
                         if (!cut.isNull() && !cut.save(j.out))
                             j.error = tr("Could not save %1").arg(QDir::toNativeSeparators(j.out));
                         if (cut.isNull() && j.error.isEmpty())
                             j.error = tr("Could not read the image.");
                         ++done;
                     }
                 }))
        return 0;
    QVector<MediaItem> added;
    QStringList errors;
    for (const Job& j : jobs) {
        if (!j.error.isEmpty()) {
            errors << QStringLiteral("%1: %2").arg(j.name, j.error);
            continue;
        }
        const ImportOutcome o = MediaImporter::importOne(j.out, m_thumbs);
        if (o.error.isEmpty())
            added.push_back(o.item);
    }
    if (!added.isEmpty())
        m_project->undoStack()->push(std::make_unique<AddMediaCommand>(m_project.get(), added));
    if (!errors.isEmpty())
        warn(tr("Remove Background"), errors.join(QLatin1Char('\n')));
    return int(added.size());
}

} // namespace mf
