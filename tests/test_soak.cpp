// Phase 9: long-session soak test. Repeats a realistic editing session in the
// real main window and checks that memory does not keep growing.
//   default:            a short run (6 sessions) on every test run
//   MF_SOAK_MINUTES=60: a full one-hour session (writes soak.csv to %TEMP%)

#include "AppSettings.h"
#include "Exporter.h"
#include "LayerOps.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "MotionPresets.h"
#include "PlaybackEngine.h"
#include "Project.h"
#include "RenderQueue.h"
#include "SystemMonitor.h"
#include "TemplateEngine.h"
#include "TemplateWizard.h"
#include "TestMedia.h"
#include "TimelineCommands.h"
#include "TimelinePanel.h"
#include "TimelineWidget.h"
#include "UndoStack.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

QString soakMusic()
{
    const QString f = QDir(test::media().dir).filePath("soak_music.mp3");
    if (!QFileInfo::exists(f)) {
        QProcess p;
        p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
                {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                 "aevalsrc='0.7*sin(2*PI*55*t)*exp(-20*mod(t,0.5))+0.08*sin(2*PI*440*t)':s=44100:d=30", "-c:a",
                 "libmp3lame", "-b:a", "128k", f});
        p.waitForFinished(60000);
    }
    return f;
}

double mb(qint64 bytes) { return double(bytes) / (1024.0 * 1024.0); }

// One complete editing session; returns false on a failure.
bool session(MainWindow& w, const QString& dir, int n, const QVector<TemplateDef>& templates)
{
    const auto& tm = test::media();
    // 1. Generate a video from a template (new project, imports, beats).
    TemplateRequest req;
    for (const TemplateDef& t : templates)
        if (t.id == QLatin1String("product-ad"))
            req.tpl = t;
    req.fileLists["products"] = {tm.png, tm.video, tm.hd, tm.svg};
    req.files["music"] = soakMusic();
    req.texts["headline"] = QStringLiteral("Session %1").arg(n);
    req.projectName = QStringLiteral("Soak %1").arg(n);
    req.canvas = QSize(1280, 720);
    req.newProject = true;
    if (!w.createFromTemplate(req))
        return false;
    Project* p = w.project();
    // 2. Scrub and play.
    PlaybackEngine* e = w.engine();
    for (int i = 0; i < 25; ++i) {
        e->seek(Flicks((i * 7 % 25) * S / 2));
        QTest::qWait(15);
    }
    e->play();
    QTest::qWait(1500);
    e->pause();
    // 3. Edits with undo / redo, effects, motion presets.
    QStringList videoClips;
    for (const Track& t : p->timeline()->tracks())
        if (t.type == TrackType::Video)
            for (const Clip& c : t.clips)
                videoClips << c.id;
    for (int i = 0; i < std::min<qsizetype>(6, videoClips.size()); ++i) {
        const Clip* c = p->timeline()->findClip(videoClips[i]);
        if (!c)
            continue;
        timeline_ops::splitAt(*p, {c->id}, c->start + c->duration / 2);
        layer_ops::addEffect(*p, videoClips[i], i % 2 ? QStringLiteral("glow") : QStringLiteral("vignette"));
        timeline_ops::updateClip(*p, videoClips[i], [&](Clip& cl) { applyMotionPresetRelative(cl, "kenburns-in", {1280, 720}); },
                                 QStringLiteral("Motion"));
    }
    for (int i = 0; i < 10; ++i)
        p->undoStack()->undo();
    for (int i = 0; i < 10; ++i)
        p->undoStack()->redo();
    w.timelinePanel()->timeline()->zoomToFit();
    QTest::qWait(50);
    // 4. Export 2 s at a small size through the render queue.
    ExportSettings s;
    s.outputPath = QDir(dir).filePath(QStringLiteral("soak_%1.mp4").arg(n % 3));
    s.encoder = QStringLiteral("libopenh264");
    s.size = QSize(320, 180);
    s.end = 2 * S;
    const int job = w.queueExport(s, QStringLiteral("soak"));
    if (!w.renderQueue()->waitForIdle(120000) || w.renderQueue()->job(job)->status != RenderQueue::Status::Done)
        return false;
    w.renderQueue()->clearFinished();
    // 5. Logo previews (Logo Reveal Studio path) every few sessions.
    if (n % 3 == 0) {
        Project lp;
        const ImportOutcome o = MediaImporter::importOne(tm.svg, nullptr);
        lp.insertMedia(0, o.item);
        GeneratorInput in;
        in.media["logo"] = o.item.id;
        for (const TemplateDef& t : templates)
            if (t.category == QLatin1String("Logo Reveal"))
                renderTemplatePreview(t, in, lp, {160, 90}, 4);
    }
    // 6. Save and close.
    if (!w.saveProject())
        return false;
    return w.closeProject();
}
} // namespace

TEST(Soak, LongSessionMemoryStaysBounded)
{
    const double minutes = qEnvironmentVariable("MF_SOAK_MINUTES").toDouble();
    const int shortSessions = 6;
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    w.resize(1280, 800);
    w.show();
    const QVector<TemplateDef> templates = loadTemplates({});
    SystemMonitor mon;
    QVector<double> privateMb, workingMb;
    QElapsedTimer clock;
    clock.start();
    QFile csv(QDir(qEnvironmentVariable("TEMP", "D:/tmp")).filePath("soak.csv"));
    if (minutes > 0 && csv.open(QIODevice::WriteOnly | QIODevice::Truncate))
        csv.write("session,minutes,private_mb,working_set_mb\n");
    for (int n = 0;; ++n) {
        if (minutes > 0 ? clock.elapsed() > minutes * 60000.0 : n >= shortSessions)
            break;
        ASSERT_TRUE(session(w, dir.path(), n, templates)) << "session " << n;
        QTest::qWait(300); // let background work settle
        const SystemSnapshot snap = mon.sample();
        privateMb << mb(snap.appPrivate);
        workingMb << mb(snap.appWorkingSet);
        if (csv.isOpen()) {
            csv.write(QStringLiteral("%1,%2,%3,%4\n").arg(n).arg(clock.elapsed() / 60000.0, 0, 'f', 2)
                          .arg(privateMb.last(), 0, 'f', 1).arg(workingMb.last(), 0, 'f', 1).toUtf8());
            csv.flush();
        }
    }
    ASSERT_GE(privateMb.size(), 4);
    // Ignore the first two sessions (caches and decoders warm up), then
    // compare the start and the end of the run.
    const int warm = 2;
    const int third = std::max(1, int(privateMb.size() - warm) / 3);
    auto avg = [&](int from, int count) {
        double s = 0;
        for (int i = from; i < from + count; ++i)
            s += privateMb[i];
        return s / count;
    };
    const double early = avg(warm, third);
    const double late = avg(int(privateMb.size()) - third, third);
    const double peak = *std::max_element(privateMb.begin(), privateMb.end());
    std::cout << "[ perf ] soak: " << privateMb.size() << " sessions in " << clock.elapsed() / 60000.0
              << " min; private memory early " << early << " MB, late " << late << " MB, peak " << peak
              << " MB; working set last " << workingMb.last() << " MB" << std::endl;
    EXPECT_LT(late - early, minutes > 0 ? 60.0 : 80.0) << "memory keeps growing";
    EXPECT_LT(peak, 2500.0) << "stays well inside 16 GB";
}

// Diagnostic (opt-in: MF_LEAK_HUNT=<iterations>): repeats each part of the
// session alone and reports memory growth per repetition, to find leaks.
TEST(Soak, LeakHunt)
{
    const int iterations = qEnvironmentVariable("MF_LEAK_HUNT").toInt();
    if (iterations <= 0)
        GTEST_SKIP() << "set MF_LEAK_HUNT=<iterations>";
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    w.resize(1280, 800);
    w.show();
    const QVector<TemplateDef> templates = loadTemplates({});
    SystemMonitor mon;
    const auto& tm = test::media();
    auto templateRequest = [&](int n) {
        TemplateRequest req;
        for (const TemplateDef& t : templates)
            if (t.id == QLatin1String("product-ad"))
                req.tpl = t;
        req.fileLists["products"] = {tm.png, tm.video, tm.hd, tm.svg};
        req.files["music"] = soakMusic();
        req.texts["headline"] = QStringLiteral("Session %1").arg(n);
        req.projectName = QStringLiteral("Leak %1").arg(n);
        req.canvas = QSize(1280, 720);
        req.newProject = true;
        return req;
    };
    auto measure = [&](const char* name, const std::function<void(int)>& step) {
        for (int i = 0; i < 4; ++i)
            step(i); // warm up
        QTest::qWait(300);
        const double before = mb(mon.sample().appPrivate);
        for (int i = 0; i < iterations; ++i)
            step(i + 4);
        QTest::qWait(300);
        const double after = mb(mon.sample().appPrivate);
        std::cout << "[ leak ] " << name << ": " << before << " -> " << after << " MB, "
                  << (after - before) * 1024.0 / iterations << " KB per repetition" << std::endl;
    };
    measure("template+close", [&](int n) {
        ASSERT_TRUE(w.createFromTemplate(templateRequest(n)));
        ASSERT_TRUE(w.closeProject());
    });
    ASSERT_TRUE(w.createFromTemplate(templateRequest(0)));
    measure("seek+play", [&](int n) {
        for (int i = 0; i < 10; ++i) {
            w.engine()->seek(Flicks(((i + n) * 7 % 25) * S / 2));
            QTest::qWait(10);
        }
        w.engine()->play();
        QTest::qWait(300);
        w.engine()->pause();
    });
    measure("edits+undo", [&](int) {
        Project* p = w.project();
        QStringList clips;
        for (const Track& t : p->timeline()->tracks())
            if (t.type == TrackType::Video)
                for (const Clip& c : t.clips)
                    clips << c.id;
        const Clip* c = p->timeline()->findClip(clips.first());
        timeline_ops::splitAt(*p, {c->id}, c->start + c->duration / 2);
        layer_ops::addEffect(*p, clips.first(), QStringLiteral("glow"));
        p->undoStack()->undo();
        p->undoStack()->undo();
    });
    measure("export", [&](int n) {
        ExportSettings s;
        s.outputPath = QDir(dir.path()).filePath(QStringLiteral("leak_%1.mp4").arg(n % 2));
        s.encoder = QStringLiteral("libopenh264");
        s.size = QSize(320, 180);
        s.end = S;
        w.queueExport(s, QStringLiteral("leak"));
        ASSERT_TRUE(w.renderQueue()->waitForIdle(60000));
        w.renderQueue()->clearFinished();
    });
    measure("save", [&](int) { ASSERT_TRUE(w.saveProject()); });
    measure("logo previews", [&](int) {
        Project lp;
        const ImportOutcome o = MediaImporter::importOne(tm.svg, nullptr);
        lp.insertMedia(0, o.item);
        GeneratorInput in;
        in.media["logo"] = o.item.id;
        for (const TemplateDef& t : templates)
            if (t.category == QLatin1String("Logo Reveal"))
                renderTemplatePreview(t, in, lp, {160, 90}, 2);
    });
}

// Finer bisection of "template+close" (opt-in: MF_LEAK_HUNT=<iterations>).
TEST(Soak, LeakHuntProjectParts)
{
    const int iterations = qEnvironmentVariable("MF_LEAK_HUNT").toInt();
    if (iterations <= 0)
        GTEST_SKIP() << "set MF_LEAK_HUNT=<iterations>";
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    w.resize(1280, 800);
    w.show();
    const QVector<TemplateDef> templates = loadTemplates({});
    TemplateDef ad;
    for (const TemplateDef& t : templates)
        if (t.id == QLatin1String("product-ad"))
            ad = t;
    SystemMonitor mon;
    const auto& tm = test::media();
    auto measure = [&](const char* name, const std::function<void(int)>& step) {
        for (int i = 0; i < 4; ++i)
            step(i);
        QTest::qWait(300);
        const double before = mb(mon.sample().appPrivate);
        for (int i = 0; i < iterations; ++i)
            step(i + 4);
        QTest::qWait(300);
        const double after = mb(mon.sample().appPrivate);
        std::cout << "[ leak ] " << name << ": " << (after - before) * 1024.0 / iterations << " KB per repetition"
                  << std::endl;
    };
    int n = 0;
    auto fresh = [&] { return w.newProject(ProjectSettings{}, QDir(dir.path()).filePath(QStringLiteral("P%1.mfproj").arg(n++))); };
    measure("empty project open+close", [&](int) {
        ASSERT_TRUE(fresh());
        ASSERT_TRUE(w.closeProject());
    });
    QVector<MediaItem> items;
    for (const QString& f : {tm.png, tm.video, tm.hd, tm.svg})
        items << MediaImporter::importOne(f, w.thumbnails()).item;
    items << MediaImporter::importOne(soakMusic(), w.thumbnails()).item;
    measure("project + 5 media + close", [&](int) {
        ASSERT_TRUE(fresh());
        for (int i = 0; i < items.size(); ++i)
            w.project()->insertMedia(i, items[i]);
        QTest::qWait(30);
        ASSERT_TRUE(w.closeProject());
    });
    ASSERT_TRUE(fresh());
    for (int i = 0; i < items.size(); ++i)
        w.project()->insertMedia(i, items[i]);
    GeneratorInput in;
    in.lists["products"] = {items[0].id, items[1].id, items[2].id, items[3].id};
    in.media["music"] = items[4].id;
    measure("generate (no apply)", [&](int k) {
        in.texts["headline"] = QStringLiteral("Session %1").arg(k);
        ASSERT_TRUE(generateVideo(ad, in, *w.project(), nullptr).ok);
    });
    measure("apply + undo", [&](int k) {
        in.texts["headline"] = QStringLiteral("Session %1").arg(k);
        const GeneratorResult r = generateVideo(ad, in, *w.project(), nullptr);
        applyGenerated(*w.project(), ad, r);
        QTest::qWait(30);
        w.project()->undoStack()->undo();
        QTest::qWait(30);
    });
    measure("rebuild render context", [&](int) {
        w.rebuildRenderContext();
        QTest::qWait(10);
    });
    measure("timeline repaint", [&](int) {
        w.timelinePanel()->timeline()->zoomToFit();
        w.timelinePanel()->timeline()->repaint();
    });
}
