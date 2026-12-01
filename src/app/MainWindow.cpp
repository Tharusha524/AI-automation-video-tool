#include "MainWindow.h"

#include "AppSettings.h"
#include "AutosaveManager.h"
#include "HomePage.h"
#include "InspectorPanel.h"
#include "Logger.h"
#include "MediaImporter.h"
#include "MediaLibraryPanel.h"
#include "MediaProbe.h"
#include "MediaRelinker.h"
#include "NewProjectDialog.h"
#include "ProjectCommands.h"
#include "ProjectStore.h"
#include "SettingsDialog.h"
#include "ThumbnailCache.h"
#include "ViewerPanel.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QListView>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTime>
#include <QToolButton>
#include <QUrl>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

namespace mf {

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
    setWindowTitle(QStringLiteral("MotionForge Studio"));
    setAcceptDrops(true);
    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);
    resize(1440, 860);

    m_thumbs = new ThumbnailCache(settings.folder(Folder::Cache), this);
    m_importer = new MediaImporter(m_thumbs, this);
    m_autosave = new AutosaveManager(settings.folder(Folder::Autosave), this);

    m_central = new QStackedWidget(this);
    m_home = new HomePage(settings, m_central);
    m_viewer = new ViewerPanel(m_central);
    m_central->addWidget(m_home);
    m_central->addWidget(m_viewer);
    setCentralWidget(m_central);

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

    m_session.begin();
    applySettings();
    showHome();
    updateActions();
}

MainWindow::~MainWindow()
{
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
    m_actSave = make(tr("&Save"), QKeySequence::Save, [this] { saveProject(); });
    m_actSaveAs = make(tr("Save &As…"), QKeySequence::SaveAs, &MainWindow::onSaveAs);
    m_actImport = make(tr("&Import Media…"), QKeySequence(Qt::CTRL | Qt::Key_I), &MainWindow::onImport);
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
}

void MainWindow::createDocks()
{
    m_library = new MediaLibraryPanel(m_thumbs, this);
    m_libraryDock = new QDockWidget(tr("Media Library"), this);
    m_libraryDock->setObjectName(QStringLiteral("dock.mediaLibrary"));
    m_libraryDock->setWidget(m_library);
    addDockWidget(Qt::LeftDockWidgetArea, m_libraryDock);

    m_inspector = new InspectorPanel(this);
    m_inspectorDock = new QDockWidget(tr("Inspector"), this);
    m_inspectorDock->setObjectName(QStringLiteral("dock.inspector"));
    m_inspectorDock->setWidget(m_inspector);
    addDockWidget(Qt::RightDockWidgetArea, m_inspectorDock);

    resizeDocks({m_libraryDock, m_inspectorDock}, {420, 320}, Qt::Horizontal);

    // Delete key works only while the library has focus (not in text fields elsewhere).
    m_actRemove->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    m_library->view()->addAction(m_actRemove);

    connect(m_library, &MediaLibraryPanel::importRequested, this, &MainWindow::onImport);
    connect(m_library, &MediaLibraryPanel::filesDropped, this, &MainWindow::importFiles);
    connect(m_library, &MediaLibraryPanel::currentMediaChanged, this, &MainWindow::onCurrentMediaChanged);
    connect(m_library, &MediaLibraryPanel::removeRequested, this, &MainWindow::onRemoveMedia);
    connect(m_library, &MediaLibraryPanel::relinkRequested, this, &MainWindow::onRelinkMedia);
    connect(m_library, &MediaLibraryPanel::findMissingRequested, this, &MainWindow::onFindMissing);
    connect(m_library, &MediaLibraryPanel::revealRequested, this, &MainWindow::onRevealMedia);
}

void MainWindow::createMenus()
{
    QMenu* file = menuBar()->addMenu(tr("&File"));
    file->addAction(m_actNew);
    file->addAction(m_actOpen);
    m_recentMenu = file->addMenu(tr("Open &Recent"));
    file->addSeparator();
    file->addAction(m_actSave);
    file->addAction(m_actSaveAs);
    file->addSeparator();
    file->addAction(m_actImport);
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

    m_windowMenu = menuBar()->addMenu(tr("&Window"));
    m_windowMenu->addAction(m_libraryDock->toggleViewAction());
    m_windowMenu->addAction(m_inspectorDock->toggleViewAction());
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
}

// ======================================================= project lifecycle
void MainWindow::setProject(std::unique_ptr<Project> project)
{
    m_importer->cancel();
    m_autosave->setProject(nullptr);
    m_library->setProject(nullptr);
    m_inspector->setProject(nullptr);
    m_viewer->showMedia(nullptr);
    m_project = std::move(project);

    if (m_project) {
        Project* p = m_project.get();
        connect(p, &Project::modifiedChanged, this, &MainWindow::updateTitle);
        connect(p, &Project::filePathChanged, this, &MainWindow::updateTitle);
        connect(p->undoStack(), &UndoStack::changed, this, &MainWindow::updateActions);
        m_library->setProject(p);
        m_inspector->setProject(p);
        m_autosave->setProject(p);
        showWorkspace();
        if (!p->workspaceState().isEmpty())
            restoreState(p->workspaceState());
    } else {
        showHome();
    }
    m_autosaveLabel->clear();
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
    if (!ProjectStore::save(*m_project, target, opt, &error)) {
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
           "<li>SQLite — public domain</li>"
           "</ul>"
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
        m_workspaceMenu->addAction(name, this, [this, name] { restoreState(m_settings.workspace(name)); })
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
    m_libraryDock->hide();
    m_inspectorDock->hide();
    m_central->setCurrentWidget(m_home);
    m_home->refresh();
}

void MainWindow::showWorkspace()
{
    m_central->setCurrentWidget(m_viewer);
    if (!m_workspaceVisible) {
        m_workspaceVisible = true;
        if (m_workspaceLayout.isEmpty() || !restoreState(m_workspaceLayout))
            applyDefaultLayout();
        // A layout saved while docks were hidden would keep them hidden.
        if (m_libraryDock->isHidden() && m_inspectorDock->isHidden()) {
            m_libraryDock->show();
            m_inspectorDock->show();
        }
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
    addDockWidget(Qt::LeftDockWidgetArea, m_libraryDock);
    addDockWidget(Qt::RightDockWidgetArea, m_inspectorDock);
    const int w = std::max(width(), 1024);
    resizeDocks({m_libraryDock, m_inspectorDock}, {w * 30 / 100, w * 22 / 100}, Qt::Horizontal);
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
    m_actSaveAs->setEnabled(has);
    m_actImport->setEnabled(has);
    m_actClose->setEnabled(has);
    m_actRemove->setEnabled(has);
    m_actFindMissing->setEnabled(has);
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

} // namespace mf
