// Integration tests that drive the real main window (headless).

#include "AppSettings.h"
#include "AutosaveManager.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "ClipInspector.h"
#include "Effects.h"
#include "LayerOps.h"
#include "MonitorPanel.h"
#include "PlaybackEngine.h"
#include "TimelineWidget.h"
#include "TimelinePanel.h"
#include "ProjectStore.h"
#include "SessionGuard.h"
#include "TestMedia.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>

#include <QTest>

#include <gtest/gtest.h>

using namespace mf;

namespace {
bool waitForImport(MainWindow& w, int timeoutMs = 60000)
{
    QSignalSpy spy(w.importer(), &MediaImporter::batchFinished);
    if (!w.importer()->isBusy())
        return true;
    QElapsedTimer t;
    t.start();
    while (w.importer()->isBusy() && t.elapsed() < timeoutMs)
        spy.wait(200);
    QCoreApplication::processEvents();
    return !w.importer()->isBusy();
}

ProjectSettings settingsNamed(const QString& name)
{
    ProjectSettings s;
    s.name = name;
    return s;
}
} // namespace

TEST(MainWindow, CreateImportUndoSaveReopen)
{
    QTemporaryDir dir;
    const auto& tm = test::media();
    const QString file = QDir(dir.path()).filePath(QStringLiteral("Demo.mfproj"));
    {
        MainWindow w(*AppSettings::global());
        w.setInteractive(false);
        ASSERT_TRUE(w.newProject(settingsNamed(QStringLiteral("Demo")), file));
        ASSERT_TRUE(QFileInfo::exists(file)) << "new projects are saved immediately";
        EXPECT_FALSE(w.project()->isModified());

        w.importFiles({tm.video, tm.wav, tm.png, tm.svg, tm.mp3});
        ASSERT_TRUE(waitForImport(w));
        ASSERT_EQ(w.project()->mediaCount(), 5);
        EXPECT_TRUE(w.project()->isModified());

        // The whole import is one undo step.
        w.project()->undoStack()->undo();
        EXPECT_EQ(w.project()->mediaCount(), 0);
        w.project()->undoStack()->redo();
        EXPECT_EQ(w.project()->mediaCount(), 5);

        // Importing the same files again adds nothing.
        w.importFiles({tm.video, tm.png});
        ASSERT_TRUE(waitForImport(w));
        EXPECT_EQ(w.project()->mediaCount(), 5);

        ASSERT_TRUE(w.saveProject());
        EXPECT_FALSE(w.project()->isModified());
        ASSERT_TRUE(w.closeProject());
        EXPECT_EQ(w.project(), nullptr);

        ASSERT_TRUE(w.openProject(file));
        ASSERT_NE(w.project(), nullptr);
        EXPECT_EQ(w.project()->mediaCount(), 5);
        EXPECT_EQ(w.project()->settings().name, QStringLiteral("Demo"));
        EXPECT_FALSE(w.project()->isModified());
        EXPECT_TRUE(AppSettings::global()->recentProjects().contains(QDir::cleanPath(file)));
    }
}

TEST(MainWindow, MissingMediaIsDetectedAndRelinkedFromFolder)
{
    QTemporaryDir dir;
    const auto& tm = test::media();
    const QString mediaDir = QDir(dir.path()).filePath(QStringLiteral("footage"));
    QDir().mkpath(mediaDir);
    const QString clip = mediaDir + QStringLiteral("/intro.mp4");
    ASSERT_TRUE(QFile::copy(tm.video, clip));
    const QString file = QDir(dir.path()).filePath(QStringLiteral("Relink.mfproj"));

    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(settingsNamed(QStringLiteral("Relink")), file));
    w.importFiles({clip});
    ASSERT_TRUE(waitForImport(w));
    ASSERT_TRUE(w.saveProject());
    ASSERT_TRUE(w.closeProject());

    // Move the footage somewhere unrelated.
    const QString elsewhere = QDir(dir.path()).filePath(QStringLiteral("archive/2026"));
    QDir().mkpath(elsewhere);
    ASSERT_TRUE(QFile::rename(clip, elsewhere + QStringLiteral("/intro.mp4")));

    ASSERT_TRUE(w.openProject(file));
    EXPECT_EQ(w.project()->missingMediaCount(), 1);

    EXPECT_EQ(w.relinkFromFolder(QDir(dir.path()).filePath(QStringLiteral("archive"))), 1);
    EXPECT_EQ(w.project()->missingMediaCount(), 0);
    EXPECT_EQ(w.project()->media()[0].path, QDir::cleanPath(elsewhere + QStringLiteral("/intro.mp4")));

    w.project()->undoStack()->undo();
    EXPECT_EQ(w.project()->missingMediaCount(), 1);
}

TEST(MainWindow, CrashRecoveryRestoresAutosave)
{
    QTemporaryDir dir;
    const auto& tm = test::media();
    const QString file = QDir(dir.path()).filePath(QStringLiteral("Crashy.mfproj"));
    QString autosavePath;
    {
        MainWindow w(*AppSettings::global());
        w.setInteractive(false);
        ASSERT_TRUE(w.newProject(settingsNamed(QStringLiteral("Crashy")), file));
        w.importFiles({tm.video, tm.png});
        ASSERT_TRUE(waitForImport(w));
        ASSERT_TRUE(w.autosave()->autosaveNow());
        autosavePath = w.autosave()->lastAutosavePath();
        ASSERT_FALSE(autosavePath.isEmpty());
        // Note: the project file on disk still has 0 media (never saved).
        EXPECT_EQ(ProjectStore::readHeader(file).mediaCount, 0);

        // Simulate a crash: copy this session's lock under a dead PID.
        SessionInfo info;
        w.session().flush(); // lock-file updates are written in the background
        ASSERT_TRUE(SessionGuard::readLockFile(w.session().lockFile(), &info));
        EXPECT_EQ(info.autosavePath, autosavePath);
        info.pid = 999999; // not running
        info.lockFile = QFileInfo(w.session().lockFile()).absolutePath() + QStringLiteral("/session_999999.json");
        ASSERT_TRUE(SessionGuard::writeLockFile(info));
    }

    MainWindow w2(*AppSettings::global());
    w2.setInteractive(false);
    const QVector<SessionInfo> crashed = w2.session().findCrashedSessions();
    ASSERT_EQ(crashed.size(), 1);
    ASSERT_TRUE(w2.recoverSession(crashed.first()));
    ASSERT_NE(w2.project(), nullptr);
    EXPECT_EQ(w2.project()->mediaCount(), 2) << "unsaved work came back";
    EXPECT_EQ(w2.project()->filePath(), QDir::cleanPath(file));
    EXPECT_TRUE(w2.project()->isModified());
    EXPECT_TRUE(w2.session().findCrashedSessions().isEmpty()) << "lock consumed";
}

TEST(MainWindow, UiStaysResponsiveWhileImporting20Files)
{
    QTemporaryDir dir;
    const QStringList bulk = test::makeBulkSet(QDir(dir.path()).filePath(QStringLiteral("bulk")), 20);
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(settingsNamed(QStringLiteral("Bulk")), QDir(dir.path()).filePath(QStringLiteral("Bulk.mfproj"))));

    // Let the window finish its one-time layout/style work before measuring.
    QTest::qWait(500);

    // Measure the longest gap between UI timer ticks during the import.
    QElapsedTimer clock;
    qint64 last = 0, worst = 0;
    QTimer tick;
    tick.setTimerType(Qt::PreciseTimer);
    tick.setInterval(5);
    QObject::connect(&tick, &QTimer::timeout, [&] {
        const qint64 now = clock.elapsed();
        worst = std::max(worst, now - last);
        last = now;
    });
    clock.start();
    tick.start();
    w.importFiles(bulk);
    ASSERT_TRUE(waitForImport(w));
    tick.stop();

    EXPECT_EQ(w.project()->mediaCount(), 20);
    std::cout << "[ perf ] imported 20 files in " << clock.elapsed() << " ms; longest UI stall " << worst << " ms\n";
    EXPECT_LT(worst, 100) << "UI thread was blocked during import (100 ms is the perceptible limit)";
}

TEST(MainWindow, TimelineEditPlaybackSaveReopen)
{
    QTemporaryDir dir;
    const auto& tm = test::media();
    const QString file = QDir(dir.path()).filePath(QStringLiteral("Edit.mfproj"));
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(settingsNamed(QStringLiteral("Edit")), file));
    w.importFiles({tm.numbered, tm.loudWav});
    ASSERT_TRUE(waitForImport(w));
    ASSERT_EQ(w.project()->mediaCount(), 2);

    QString numberedId;
    for (const MediaItem& m : w.project()->media())
        if (m.path.endsWith(QStringLiteral("numbered.mp4")))
            numberedId = m.id;
    w.appendToTimeline({numberedId});
    const Timeline* tl = w.project()->timeline();
    EXPECT_EQ(tl->duration(), 6 * kFlicksPerSecond);

    // Seek the program monitor to frame 40 (project is 30 fps; the clip is 25 fps).
    w.rebuildRenderContext();
    QSignalSpy frames(w.engine(), &PlaybackEngine::frameReady);
    const Flicks at = time::frameToFlicks(40, {25, 1});
    w.engine()->seek(at);
    QElapsedTimer t;
    t.start();
    int shown = -1;
    while (t.elapsed() < 5000 && shown != 40) {
        frames.wait(100);
        if (!frames.isEmpty()) {
            const QImage img = frames.last().at(0).value<QImage>();
            shown = test::frameIndexFromColour(img.copy(img.width() / 2 - 8, img.height() / 2 - 8, 16, 16));
        }
    }
    EXPECT_EQ(shown, 40);

    // Split at the playhead (nothing selected -> everything under the playhead).
    w.timelinePanel()->timeline()->clearSelection();
    w.splitAtPlayhead();
    const QString v1 = tl->trackIds(TrackType::Video)[0];
    ASSERT_EQ(tl->track(v1)->clips.size(), 2);

    ASSERT_TRUE(w.saveProject());
    ASSERT_TRUE(w.closeProject());
    ASSERT_TRUE(w.openProject(file));
    const Timeline* reopened = w.project()->timeline();
    EXPECT_EQ(reopened->track(reopened->trackIds(TrackType::Video)[0])->clips.size(), 2);
    EXPECT_EQ(reopened->duration(), 6 * kFlicksPerSecond);
}

TEST(MainWindow, LayersAndOnCanvasTransformHandles)
{
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(settingsNamed(QStringLiteral("Layers")), QDir(dir.path()).filePath(QStringLiteral("L.mfproj"))));
    w.addLayer(ClipKind::Solid, SolidStyle().toJson());
    const QStringList sel = w.timelinePanel()->timeline()->selectedClips();
    ASSERT_EQ(sel.size(), 1);
    const QString id = sel.first();
    EXPECT_EQ(w.clipInspector()->clipId(), id) << "inspector follows the selection";
    w.rebuildRenderContext();
    auto clip = [&] { return *w.project()->timeline()->findClip(id); };

    // Move: drag 100 px right and 50 px down in canvas coordinates.
    FrameView* view = w.monitor()->view();
    const int undoBefore = w.project()->undoStack()->count();
    emit view->transformDrag(int(FrameView::DragMode::Move), QPointF(960, 540), QPointF(1000, 560), false);
    emit view->transformDrag(int(FrameView::DragMode::Move), QPointF(960, 540), QPointF(1060, 590), true);
    EXPECT_EQ(clip().value(prop::PosX, 0), 100.0);
    EXPECT_EQ(clip().value(prop::PosY, 0), 50.0);
    EXPECT_EQ(w.project()->undoStack()->count(), undoBefore + 1) << "one drag = one undo step";

    // Scale: anchor is at the layer centre (1060, 590); dragging from 200 px to 300 px away = 150 %.
    emit view->transformDrag(int(FrameView::DragMode::Scale), QPointF(1260, 590), QPointF(1360, 590), true);
    EXPECT_NEAR(clip().value(prop::ScaleX, 0), 150.0, 0.1);
    EXPECT_NEAR(clip().value(prop::ScaleY, 0), 150.0, 0.1);

    // Rotate: from straight right of the anchor to straight below = +90 degrees (clockwise).
    emit view->transformDrag(int(FrameView::DragMode::Rotate), QPointF(1160, 590), QPointF(1060, 690), true);
    EXPECT_NEAR(clip().value(prop::Rotation, 0), 90.0, 0.1);

    w.project()->undoStack()->undo();
    w.project()->undoStack()->undo();
    w.project()->undoStack()->undo();
    EXPECT_EQ(clip().value(prop::PosX, 0), 0.0);
    EXPECT_EQ(clip().value(prop::ScaleX, 0), 100.0);
    EXPECT_EQ(clip().value(prop::Rotation, 0), 0.0);

    // Text layer: added on a free track, saved and reopened intact.
    w.addLayer(ClipKind::Text, TextStyle().toJson());
    ASSERT_TRUE(w.saveProject());
    const QString file = w.project()->filePath();
    ASSERT_TRUE(w.closeProject());
    ASSERT_TRUE(w.openProject(file));
    int texts = 0, solids = 0;
    for (const Track& t : w.project()->timeline()->tracks())
        for (const Clip& c : t.clips) {
            texts += c.kind == ClipKind::Text;
            solids += c.kind == ClipKind::Solid;
        }
    EXPECT_EQ(texts, 1);
    EXPECT_EQ(solids, 1);
}

TEST(MainWindow, EffectsMasksTransitionsThroughTheUi)
{
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(settingsNamed(QStringLiteral("Fx")), QDir(dir.path()).filePath(QStringLiteral("Fx.mfproj"))));
    w.addLayer(ClipKind::Solid, SolidStyle().toJson());
    const QString id = w.timelinePanel()->timeline()->selectedClips().value(0);
    ASSERT_FALSE(id.isEmpty());

    w.applyEffectTo(id, "fx", "blur", false);
    w.applyEffectTo(id, "fx", "vignette", false);
    w.applyEffectTo(id, "tr", "dissolve", false); // In
    w.applyEffectTo(id, "tr", "slide", true);     // Out
    const auto look = [&] { return LayerLook::fromJson(w.project()->timeline()->findClip(id)->look); };
    ASSERT_EQ(look().effects.size(), 2);
    EXPECT_EQ(look().effects[0].type, QStringLiteral("blur"));
    EXPECT_EQ(look().in.type, QStringLiteral("dissolve"));
    EXPECT_EQ(look().out.type, QStringLiteral("slide"));
    // Defaults were stored so the inspector shows what is rendered.
    const QString radius = effectPropertyName(look().effects[0].uid, "radius");
    EXPECT_EQ(w.project()->timeline()->findClip(id)->value(radius, 0), 10.0);

    layer_ops::addMask(*w.project(), id, MaskRef::Shape::Ellipse, QSizeF(400, 300));
    layer_ops::removeEffect(*w.project(), id, look().effects[0].uid);
    EXPECT_EQ(look().effects.size(), 1);
    EXPECT_FALSE(w.project()->timeline()->findClip(id)->props.contains(radius)) << "effect parameters removed too";
    w.project()->undoStack()->undo(); // effect back, with its parameters
    EXPECT_EQ(look().effects.size(), 2);
    EXPECT_TRUE(w.project()->timeline()->findClip(id)->props.contains(radius));

    w.addLayer(ClipKind::Camera, {});
    w.addLayer(ClipKind::Adjustment, {});
    ASSERT_TRUE(w.saveProject());
    const QString file = w.project()->filePath();
    ASSERT_TRUE(w.closeProject());
    ASSERT_TRUE(w.openProject(file));
    const Clip* c = w.project()->timeline()->findClip(id);
    ASSERT_TRUE(c);
    const LayerLook back = LayerLook::fromJson(c->look);
    EXPECT_EQ(back.effects.size(), 2);
    EXPECT_EQ(back.masks.size(), 1);
    EXPECT_EQ(back.in.type, QStringLiteral("dissolve"));
    int cameras = 0, adjustments = 0;
    for (const Track& t : w.project()->timeline()->tracks())
        for (const Clip& k : t.clips) {
            cameras += k.kind == ClipKind::Camera;
            adjustments += k.kind == ClipKind::Adjustment;
        }
    EXPECT_EQ(cameras, 1);
    EXPECT_EQ(adjustments, 1);
}
