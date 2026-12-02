#include "AutosaveManager.h"
#include "LayerContent.h"
#include "TimelineCommands.h"
#include "Project.h"
#include "ProjectStore.h"
#include "SessionGuard.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QThread>

#include <gtest/gtest.h>

using namespace mf;

namespace {
qint64 deadPid()
{
    // Start and finish a short process; its PID is then no longer running.
    QProcess p;
    p.start(QStringLiteral("cmd.exe"), {QStringLiteral("/c"), QStringLiteral("exit 0")});
    p.waitForFinished(10000);
    const qint64 pid = p.processId() ? p.processId() : 999999;
    return pid > 0 ? pid : 999999;
}

MediaItem anyItem(const QString& id)
{
    MediaItem m;
    m.id = id;
    m.path = QStringLiteral("D:/x/") + id + QStringLiteral(".png");
    m.type = MediaType::Image;
    return m;
}
} // namespace

TEST(SessionGuard, CleanExitLeavesNoLock)
{
    QTemporaryDir dir;
    {
        SessionGuard g(dir.path());
        ASSERT_TRUE(g.begin());
        EXPECT_TRUE(QFileInfo::exists(g.lockFile()));
        g.update(QStringLiteral("D:/p.mfproj"), QStringLiteral("P"), {});
        g.endCleanly();
        EXPECT_FALSE(QFileInfo::exists(g.lockFile()));
    }
    SessionGuard next(dir.path());
    next.begin();
    EXPECT_TRUE(next.findCrashedSessions().isEmpty());
    next.endCleanly();
}

TEST(SessionGuard, DetectsCrashedSession)
{
    QTemporaryDir dir;
    SessionInfo crashed;
    crashed.pid = deadPid();
    crashed.exeName = QStringLiteral("MotionForge.exe");
    crashed.started = QDateTime::currentDateTime();
    crashed.projectPath = QStringLiteral("D:/proj.mfproj");
    crashed.projectName = QStringLiteral("Lost Work");
    crashed.autosavePath = QStringLiteral("D:/autosave.mfproj");
    crashed.autosaveTime = QDateTime::currentDateTime();
    crashed.lockFile = QDir(dir.path()).filePath(QStringLiteral("session_%1.json").arg(crashed.pid));
    ASSERT_TRUE(SessionGuard::writeLockFile(crashed));

    SessionGuard g(dir.path());
    g.begin();
    const QVector<SessionInfo> found = g.findCrashedSessions();
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found[0].projectName, QStringLiteral("Lost Work"));
    EXPECT_EQ(found[0].autosavePath, QStringLiteral("D:/autosave.mfproj"));
    SessionGuard::discard(found[0]);
    EXPECT_TRUE(g.findCrashedSessions().isEmpty());
    g.endCleanly();
}

TEST(SessionGuard, RunningSessionIsNotACrash)
{
    QTemporaryDir dir;
    SessionInfo alive;
    alive.pid = QCoreApplication::applicationPid(); // this test process is alive
    alive.exeName = QFileInfo(QCoreApplication::applicationFilePath()).fileName();
    alive.lockFile = QDir(dir.path()).filePath(QStringLiteral("session_other.json"));
    ASSERT_TRUE(SessionGuard::writeLockFile(alive));
    SessionGuard g(dir.path());
    EXPECT_TRUE(g.findCrashedSessions().isEmpty());

    // Same PID but a different program name => PID was reused => crashed.
    alive.exeName = QStringLiteral("SomethingElse.exe");
    ASSERT_TRUE(SessionGuard::writeLockFile(alive));
    EXPECT_EQ(g.findCrashedSessions().size(), 1);
}

TEST(Autosave, WritesOnlyWhenChangedAndPrunes)
{
    QTemporaryDir dir;
    Project p;
    p.setFilePath(QStringLiteral("D:/Projects/Demo.mfproj"));
    AutosaveManager a(dir.path());
    a.setKeep(3);
    a.setProject(&p);

    EXPECT_FALSE(a.autosaveNow()) << "unchanged project must not be written";

    for (int i = 0; i < 5; ++i) {
        p.insertMedia(p.mediaCount(), anyItem(QStringLiteral("m%1").arg(i)));
        QThread::msleep(3); // distinct timestamps in file names
        QString err;
        ASSERT_TRUE(a.autosaveNow(&err)) << err.toStdString();
        EXPECT_FALSE(a.autosaveNow()) << "no change since last autosave";
    }
    const QStringList files = AutosaveManager::listAutosaves(dir.path(), p.id());
    EXPECT_EQ(files.size(), 3);
    EXPECT_EQ(files.first(), a.lastAutosavePath());

    // The newest autosave contains all 5 items and remembers the real project path.
    Project q;
    const LoadResult r = ProjectStore::load(q, files.first());
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(q.mediaCount(), 5);
    EXPECT_EQ(r.originPath, QStringLiteral("D:/Projects/Demo.mfproj"));
}

TEST(Autosave, SavedProjectIsNotAutosaved)
{
    QTemporaryDir dir;
    Project p;
    AutosaveManager a(dir.path());
    a.setProject(&p);
    p.insertMedia(0, anyItem(QStringLiteral("a")));
    p.markSaved();
    EXPECT_FALSE(a.autosaveNow());
}

TEST(AutosaveManager, SavesInTheBackgroundWithoutBlockingEditing)
{
    QTemporaryDir dir;
    Project p;
    for (int i = 0; i < 400; ++i) {
        TextStyle ts;
        ts.text = QStringLiteral("Layer %1").arg(i);
        timeline_ops::addGenerated(p, ClipKind::Text, ts.toJson(), Flicks(i % 40) * kFlicksPerSecond, kFlicksPerSecond);
    }
    AutosaveManager a(dir.path());
    a.setProject(&p);
    TextStyle extra;
    extra.text = "one more";
    timeline_ops::addGenerated(p, ClipKind::Text, extra.toJson(), 0, kFlicksPerSecond); // modified
    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(a.autosaveInBackground());
    const qint64 ms = t.elapsed();
    EXPECT_LT(ms, 100) << "returns at once; the disk work happens on a worker";
    EXPECT_FALSE(a.autosaveInBackground()) << "one background autosave at a time";
    // Keep editing while it writes: the file holds the state from when it started.
    timeline_ops::addGenerated(p, ClipKind::Text, extra.toJson(), 50 * kFlicksPerSecond, kFlicksPerSecond);
    QSignalSpy saved(&a, &AutosaveManager::autosaved);
    a.waitForBackgroundSave();
    ASSERT_EQ(saved.size(), 1);
    Project loaded;
    ASSERT_TRUE(ProjectStore::load(loaded, saved.first().first().toString()).ok);
    int clips = 0;
    for (const Track& tr : loaded.timeline()->tracks())
        clips += int(tr.clips.size());
    EXPECT_EQ(clips, 401) << "the snapshot, not the later edit";
    EXPECT_TRUE(a.autosaveInBackground()) << "the later edit is saved next time";
    a.waitForBackgroundSave();
}

TEST(SessionGuard, UpdatesAreWrittenInTheBackground)
{
    QTemporaryDir dir;
    SessionGuard g(dir.path());
    ASSERT_TRUE(g.begin());
    for (int i = 0; i < 50; ++i)
        g.update(QStringLiteral("D:/p%1.mfproj").arg(i), QStringLiteral("P%1").arg(i), {});
    g.flush();
    SessionInfo info;
    ASSERT_TRUE(SessionGuard::readLockFile(g.lockFile(), &info));
    EXPECT_EQ(info.projectName, "P49") << "the latest state wins";
    g.endCleanly();
    EXPECT_FALSE(QFileInfo::exists(g.lockFile()));
}
