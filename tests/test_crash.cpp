// Phase 9: crash safety with REAL process kills. The test executable starts
// itself in a child mode (MF_CRASH_CHILD), the parent kills it at a random
// moment (TerminateProcess: like a crash or power cut) and checks what is left.

#include "AppPaths.h"
#include "AppSettings.h"
#include "CrashHandler.h"
#include "Exporter.h"
#include "LayerContent.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "Particles.h"
#include "Project.h"
#include "ProjectStore.h"
#include "RenderQueue.h"
#include "TestMedia.h"
#include "TimelineCommands.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <gtest/gtest.h>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

void writeHandshake(const QStringList& lines)
{
    QFile f(qEnvironmentVariable("MF_CRASH_HANDSHAKE"));
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(lines.join('\n').toUtf8());
}

// Starts this test executable in child mode; returns the handshake lines.
QStringList startChild(QProcess& child, const QString& mode, const QString& handshake, int timeoutMs = 90000)
{
    QFile::remove(handshake);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("MF_CRASH_CHILD", mode);
    env.insert("MF_CRASH_HANDSHAKE", handshake);
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(), {"--gtest_filter=CrashChild.Run"});
    QElapsedTimer t;
    t.start();
    while (!QFileInfo::exists(handshake) && t.elapsed() < timeoutMs && child.state() != QProcess::NotRunning)
        QThread::msleep(50);
    QThread::msleep(50);
    QFile f(handshake);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).split('\n');
}

void hardKill(QProcess& child)
{
    child.kill(); // TerminateProcess on Windows: no cleanup code runs
    child.waitForFinished(10000);
}
} // namespace

// ---------------------------------------------------------------- child side
__declspec(noinline) void crashOnPurpose(volatile int* where)
{
    *where = 42; // access violation
}

__declspec(noinline) void freezeOnPurpose(int ms)
{
    static volatile int after = 0;
    QThread::msleep(ms); // the UI thread does nothing: a "hang"
    after = ms;          // keeps this frame on the stack (no tail call)
}

TEST(CrashChild, Run)
{
    const QString mode = qEnvironmentVariable("MF_CRASH_CHILD");
    if (mode.isEmpty())
        GTEST_SKIP() << "only runs as a child of the CrashSafety tests";
    if (mode == "hang") {
        crash::startHangWatchdog(QDir(qEnvironmentVariable("MF_TEST_TMP", "D:/tmp")).filePath("mf_crashes"), 2000);
        QTest::qWait(600); // heartbeats running
        writeHandshake({"freezing"});
        freezeOnPurpose(5000);
        QTest::qWait(300);
    } else if (mode == "segv") {
        writeHandshake({"crashing"});
        crashOnPurpose(nullptr);
    } else if (mode == "export") {
        MainWindow w(*AppSettings::global());
        w.setInteractive(false);
        const QString dir = QFileInfo(AppSettings::global()->fileName()).absolutePath();
        ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir).filePath("Crash.mfproj")));
        // A long (2 min) timeline so the export is still running when killed.
        SolidStyle bg;
        bg.color = 0xFF203040;
        timeline_ops::addGenerated(*w.project(), ClipKind::Solid, bg.toJson(), 0, 120 * S);
        timeline_ops::addGenerated(*w.project(), ClipKind::Particles, particlePreset("snow", 1920, 1080).toJson(), 0, 120 * S);
        ExportSettings s;
        s.outputPath = QDir(dir).filePath("Crash.mp4");
        s.encoder = "libopenh264";
        const int job = w.queueExport(s, "Crash.mp4");
        QElapsedTimer t;
        t.start();
        while ((w.renderQueue()->job(job)->progress.frame < 10 || !QFileInfo::exists(s.outputPath + ".part")) &&
               t.elapsed() < 60000)
            QTest::qWait(20);
        writeHandshake({AppSettings::global()->fileName(), s.outputPath, AppPaths::dataRoot()});
        QTest::qWait(120000); // keeps exporting until killed
    } else if (mode == "save") {
        const QString path = QDir(AppPaths::dataRoot()).filePath("Big.mfproj");
        Project p;
        const ImportOutcome o = MediaImporter::importOne(test::media().png, nullptr);
        p.insertMedia(0, o.item);
        for (int i = 0; i < 600; ++i) { // a big project: 600 layers with keyframes
            TextStyle ts;
            ts.text = QStringLiteral("Layer %1").arg(i);
            const QString id = timeline_ops::addGenerated(p, ClipKind::Text, ts.toJson(), (i % 60) * S, 2 * S);
            timeline_ops::setAnimated(p, id, prop::PosX, (i % 60) * S, true);
        }
        for (int v = 0;; ++v) {
            ProjectSettings ps = p.settings();
            ps.name = QStringLiteral("v%1").arg(v);
            p.setSettings(ps);
            QString err;
            ASSERT_TRUE(ProjectStore::save(p, path, SaveOptions{}, &err)) << err.toStdString();
            if (v == 0)
                writeHandshake({path, AppPaths::dataRoot()});
        }
    }
}

// ---------------------------------------------------------------- parent side
TEST(CrashSafety, KilledDuringExportLeavesNoBrokenFile)
{
    if (!qEnvironmentVariable("MF_CRASH_CHILD").isEmpty())
        GTEST_SKIP();
    QTemporaryDir dir;
    QProcess child;
    const QStringList hs = startChild(child, "export", dir.filePath("handshake.txt"));
    ASSERT_EQ(hs.size(), 3) << QString::fromUtf8(child.readAll()).toStdString();
    const QString ini = hs[0], target = hs[1], childRoot = hs[2];
    QThread::msleep(300 + QRandomGenerator::global()->bounded(700));
    hardKill(child);
    EXPECT_TRUE(QFileInfo::exists(target + ".part")) << "a crash really leaves the partial file";
    EXPECT_FALSE(QFileInfo::exists(target)) << "but never a finished-looking broken video";
    {
        AppSettings settings(ini); // the killed app's settings
        EXPECT_TRUE(settings.exportsInProgress().contains(target + ".part"));
        MainWindow next(settings); // next start of the app
        EXPECT_FALSE(QFileInfo::exists(target + ".part")) << "cleaned up at the next start";
        EXPECT_TRUE(settings.exportsInProgress().isEmpty());
    }
    QDir(childRoot).removeRecursively();
}

TEST(CrashSafety, KilledWhileSavingNeverCorruptsTheProject)
{
    if (!qEnvironmentVariable("MF_CRASH_CHILD").isEmpty())
        GTEST_SKIP();
    QTemporaryDir dir;
    for (int round = 0; round < 5; ++round) {
        QProcess child;
        const QStringList hs = startChild(child, "save", dir.filePath("handshake.txt"));
        ASSERT_EQ(hs.size(), 2) << QString::fromUtf8(child.readAll()).toStdString();
        QThread::msleep(100 + QRandomGenerator::global()->bounded(1500)); // somewhere inside a save
        hardKill(child);
        Project p;
        const LoadResult r = ProjectStore::load(p, hs[0]);
        EXPECT_TRUE(r.ok) << "round " << round << ": " << r.error.toStdString();
        EXPECT_TRUE(p.settings().name.startsWith('v')) << "a complete earlier or later version";
        int clips = 0;
        for (const Track& t : p.timeline()->tracks())
            clips += int(t.clips.size());
        EXPECT_EQ(clips, 600) << "round " << round;
        QDir(hs[1]).removeRecursively();
    }
}

TEST(CrashSafety, CrashesWriteAReadableReport)
{
    if (!qEnvironmentVariable("MF_CRASH_CHILD").isEmpty())
        GTEST_SKIP();
    QTemporaryDir dir;
    const qint64 started = QDateTime::currentMSecsSinceEpoch() - 1000;
    QProcess child;
    startChild(child, "segv", dir.filePath("handshake.txt"));
    child.waitForFinished(30000);
    EXPECT_NE(child.exitCode(), 0);
    const QString crashDir = QDir(qEnvironmentVariable("MF_TEST_TMP", "D:/tmp")).filePath("mf_crashes");
    const QString report = crash::lastCrashReport(crashDir, started);
    ASSERT_FALSE(report.isEmpty()) << "a crash report was written";
    QFile f(report);
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    EXPECT_TRUE(text.contains("0xC0000005")) << text.toStdString();
    EXPECT_TRUE(text.contains("crashOnPurpose")) << "function names from the PDB: " << text.toStdString();
    EXPECT_TRUE(text.contains("test_crash.cpp")) << "with source lines";
    EXPECT_TRUE(QFileInfo::exists(QString(report).replace(".txt", ".dmp"))) << "and a minidump";
}

TEST(CrashSafety, FreezesWriteAHangReport)
{
    if (!qEnvironmentVariable("MF_CRASH_CHILD").isEmpty())
        GTEST_SKIP();
    QTemporaryDir dir;
    const qint64 started = QDateTime::currentMSecsSinceEpoch() - 1000;
    QProcess child;
    startChild(child, "hang", dir.filePath("handshake.txt"));
    ASSERT_TRUE(child.waitForFinished(60000));
    const QString crashDir = QDir(qEnvironmentVariable("MF_TEST_TMP", "D:/tmp")).filePath("mf_crashes");
    const QString report = crash::lastCrashReport(crashDir, started);
    ASSERT_TRUE(report.contains("hang_")) << report.toStdString();
    QFile f(report);
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    EXPECT_TRUE(text.contains("stopped responding"));
    EXPECT_TRUE(text.contains("freezeOnPurpose")) << "the frozen thread's stack: " << text.left(3000).toStdString();
}
