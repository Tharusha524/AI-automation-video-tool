// Phase 9: performance profiling (opt-in: MF_PERF=1; prints [ perf ] lines).
// Limits are generous: they catch regressions, the printed numbers are the
// measurements reported in docs/development-report.md.

#include "AppSettings.h"
#include "ClipInspector.h"
#include "Compositor.h"
#include "LayerContent.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "Particles.h"
#include "Exporter.h"
#include "PlaybackEngine.h"
#include "RenderQueue.h"
#include "Project.h"
#include "ProjectStore.h"
#include "RenderContext.h"
#include "TemplateEngine.h"
#include "TemplateWizard.h"
#include "TestMedia.h"
#include "TimelineCommands.h"
#include "TimelinePanel.h"
#include "ThumbnailCache.h"
#include "TimelineWidget.h"
#include "Waveform.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>
#include <QTimer>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;
bool perfEnabled() { return !qEnvironmentVariable("MF_PERF").isEmpty(); }

// 1000 media clips on 4 tracks + 500 animated text layers on 6 tracks.
void buildBigProject(Project& p)
{
    const auto& tm = test::media();
    QStringList ids;
    for (const QString& f : {tm.png, tm.video, tm.svg, tm.hd}) {
        const ImportOutcome o = MediaImporter::importOne(f, nullptr);
        p.insertMedia(p.mediaCount(), o.item);
        ids << o.item.id;
    }
    QVector<Track> tracks;
    for (int t = 0; t < 10; ++t) {
        Track tr;
        tr.id = Timeline::newId();
        tr.type = TrackType::Video;
        tr.name = QStringLiteral("V%1").arg(t + 1);
        tracks << tr;
    }
    for (int i = 0; i < 1000; ++i) {
        Clip c;
        c.id = Timeline::newId();
        c.mediaId = ids[i % ids.size()];
        c.start = Flicks(i / 4) * S;
        c.duration = S;
        tracks[i % 4].clips << c;
    }
    for (int i = 0; i < 500; ++i) {
        TextStyle ts;
        ts.text = QStringLiteral("Title %1").arg(i);
        Clip c;
        c.id = Timeline::newId();
        c.kind = ClipKind::Text;
        c.content = ts.toJson();
        c.start = Flicks(i / 6) * S * 3;
        c.duration = 2 * S;
        Property px;
        Keyframe k0, k1;
        k0.time = 0;
        k0.value = -100;
        k1.time = 2 * S;
        k1.value = 100;
        px.keys = {k0, k1};
        c.props[prop::PosX] = px;
        tracks[4 + i % 6].clips << c;
    }
    Track a;
    a.id = Timeline::newId();
    a.type = TrackType::Audio;
    a.name = "A1";
    tracks << a;
    p.timeline()->setTracks(tracks);
}
} // namespace

TEST(Perf, BigProjectSaveOpenAndTimeline)
{
    if (!perfEnabled())
        GTEST_SKIP() << "set MF_PERF=1";
    QTemporaryDir dir;
    const QString file = dir.filePath("Big.mfproj");
    Project p;
    buildBigProject(p);
    QElapsedTimer t;
    t.start();
    QString err;
    ASSERT_TRUE(ProjectStore::save(p, file, SaveOptions{}, &err)) << err.toStdString();
    const qint64 saveMs = t.elapsed();
    Project q;
    t.restart();
    ASSERT_TRUE(ProjectStore::load(q, file).ok);
    const qint64 loadMs = t.elapsed();
    t.restart();
    const RenderContextPtr ctx = buildRenderContext(q, {}, true);
    const qint64 ctxMs = t.elapsed();
    Compositor comp;
    comp.render(*ctx, 30 * S, {960, 540});
    t.restart();
    for (int i = 0; i < 10; ++i)
        comp.render(*ctx, (30 + i) * S, {960, 540});
    const double frameMs = t.elapsed() / 10.0;
    // Timeline drawing with everything visible.
    ThumbnailCache thumbs(dir.path());
    WaveformCache waves(dir.path());
    TimelineWidget tw(&thumbs, &waves);
    tw.resize(1600, 520);
    tw.setProject(&q);
    tw.zoomToFit();
    QImage canvas(tw.size(), QImage::Format_ARGB32_Premultiplied);
    tw.render(&canvas);
    t.restart();
    for (int i = 0; i < 10; ++i)
        tw.render(&canvas);
    const double paintMs = t.elapsed() / 10.0;
    std::cout << "[ perf ] 1500-clip project: save " << saveMs << " ms (" << QFileInfo(file).size() / 1024
              << " KB), open " << loadMs << " ms, render context " << ctxMs << " ms, timeline paint " << paintMs
              << " ms, 960x540 frame with 7 layers " << frameMs << " ms" << std::endl;
    EXPECT_LT(saveMs, 5000);
    EXPECT_LT(loadMs, 5000);
    EXPECT_LT(paintMs, 100.0) << "timeline stays smooth";
}

TEST(Perf, AppStartupToProjectOpen)
{
    if (!perfEnabled())
        GTEST_SKIP() << "set MF_PERF=1";
    const QString exe = QDir(QCoreApplication::applicationDirPath()).filePath("MotionForge.exe");
    const QString project = "D:/MotionForge/Projects/Phase 2 Demo.mfproj";
    if (!QFileInfo::exists(project))
        GTEST_SKIP() << "demo project not found";
    const QString logDir = "D:/MotionForge/Logs";
    for (int run = 0; run < 2; ++run) { // run 0 warms the disk cache
        const QDateTime started = QDateTime::currentDateTime();
        QProcess app;
        app.start(exe, {project});
        ASSERT_TRUE(app.waitForStarted(10000));
        QDateTime opened;
        QElapsedTimer t;
        t.start();
        while (!opened.isValid() && t.elapsed() < 30000) {
            QTest::qWait(50);
            const QFileInfoList logs = QDir(logDir).entryInfoList({"*.log"}, QDir::Files, QDir::Time);
            if (logs.isEmpty())
                continue;
            QFile f(logs.first().absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly))
                continue;
            for (const QString& line : QString::fromUtf8(f.readAll()).split('\n'))
                if (line.contains("Opened project")) {
                    const QDateTime ts = QDateTime::fromString(line.left(23), "yyyy-MM-dd HH:mm:ss.zzz");
                    if (ts >= started.addMSecs(-50))
                        opened = ts;
                }
        }
        ASSERT_TRUE(opened.isValid()) << "the app opened the project";
        const qint64 ms = started.msecsTo(opened);
        if (run == 1)
            std::cout << "[ perf ] app start to project open: " << ms << " ms" << std::endl;
        EXPECT_LT(ms, 8000);
        app.terminate(); // WM_CLOSE: normal exit
        if (!app.waitForFinished(10000))
            app.kill();
    }
}

TEST(Perf, PlaybackOfAGeneratedVideoAtHalfResolution)
{
    if (!perfEnabled())
        GTEST_SKIP() << "set MF_PERF=1";
    const auto& tm = test::media();
    Project p;
    GeneratorInput in;
    for (const QString& f : {tm.png, tm.hd, tm.svg, tm.png}) {
        const ImportOutcome o = MediaImporter::importOne(f, nullptr);
        p.insertMedia(p.mediaCount(), o.item);
        in.lists["products"] << o.item.id;
    }
    in.texts["headline"] = "Summer Collection";
    const QVector<TemplateDef> all = loadTemplates({});
    for (const char* id : {"product-ad", "logo-particle-burst", "logo-depth"}) {
        for (const TemplateDef& t : all)
            if (t.id == id) {
                GeneratorInput gi = in;
                if (t.slot("logo"))
                    gi.media["logo"] = in.lists["products"][2];
                const GeneratorResult r = generateVideo(t, gi, p, nullptr);
                ASSERT_TRUE(r.ok) << id;
                applyGenerated(p, t, r);
            }
        PlaybackEngine::Options opt;
        opt.audio = false;
        PlaybackEngine e(opt);
        e.setPreviewScale(0.5);
        e.setContext(buildRenderContext(p, {}, true));
        QTest::qWait(300);
        e.play();
        QTest::qWait(4000);
        e.pause();
        const auto st = e.stats();
        std::cout << "[ perf ] preview at 1/2, " << id << ": " << st.displayedFrames / 4.0 << " fps shown, "
                  << st.droppedFrames << " dropped, " << st.renderMsAvg << " ms/frame" << std::endl;
    }
}

TEST(Perf, EditorStaysResponsiveWhileExporting)
{
    if (!perfEnabled())
        GTEST_SKIP() << "set MF_PERF=1";
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    w.resize(1400, 860);
    w.show();
    ASSERT_TRUE(w.newProject(ProjectSettings{}, dir.filePath("Resp.mfproj")));
    Project* p = w.project();
    buildBigProject(*p);
    // Baseline: the same editing without an export (what the actions cost alone).
    auto editLoop = [&](qint64 ms, bool untilExportDone) {
        QElapsedTimer clock;
        clock.start();
        qint64 last = 0, worst = 0;
        QVector<qint64> gaps;
        QTimer tick;
        tick.setInterval(16);
        QObject::connect(&tick, &QTimer::timeout, [&] {
            const qint64 now = clock.elapsed();
            gaps << now - last;
            worst = std::max(worst, now - last);
            last = now;
        });
        tick.start();
        int edits = 0;
        while ((untilExportDone ? w.renderQueue()->pendingCount() > 0 : clock.elapsed() < ms) && clock.elapsed() < 180000) {
            QElapsedTimer a;
            a.start();
            w.engine()->seek(Flicks((edits % 40) * S));
            const qint64 seekMs = a.restart();
            w.timelinePanel()->timeline()->selectClips({p->timeline()->tracks()[edits % 4].clips[edits % 50].id});
            const qint64 selMs = a.elapsed();
            if (seekMs > 100 || selMs > 100)
                std::cout << "[ slow ] action " << edits << ": seek " << seekMs << " ms, select " << selMs << " ms" << std::endl;
            ++edits;
            QTest::qWait(100);
        }
        tick.stop();
        std::sort(gaps.begin(), gaps.end());
        return std::tuple{gaps.isEmpty() ? 0 : gaps[int(gaps.size() * 0.95)], worst, edits, clock.elapsed()};
    };
    // Inspector refresh (runs on every playhead move while a clip is selected).
    w.timelinePanel()->timeline()->selectClips({p->timeline()->tracks()[4].clips[0].id}); // a text layer
    QTest::qWait(200);
    {
        QElapsedTimer r;
        r.start();
        for (int i = 0; i < 100; ++i)
            w.clipInspector()->setTime(Flicks(i) * S / 30);
        std::cout << "[ perf ] inspector refresh: " << r.elapsed() / 100.0 << " ms per playhead move" << std::endl;
    }
    const auto [bp95, bworst, bedits, bms] = editLoop(4000, false);
    std::cout << "[ perf ] editing alone: UI gaps p95 " << bp95 << " ms, worst " << bworst << " ms" << std::endl;
    ExportSettings s;
    s.outputPath = dir.filePath("resp.mp4");
    s.encoder = "libopenh264";
    s.end = 8 * S; // 8 s at 1080p
    w.queueExport(s, "resp.mp4");
    const auto [p95, worst, edits, elapsed] = editLoop(0, true);
    std::cout << "[ perf ] while exporting 8 s of 1080p (" << elapsed / 1000.0 << " s): " << edits
              << " seeks/selections; UI gaps p95 " << p95 << " ms, worst " << worst << " ms" << std::endl;
    EXPECT_LT(p95, 60) << "editing stays smooth";
    EXPECT_LT(worst, 400) << "no noticeable freeze";
}

// Where a heavy template spends its render time (each layer removed in turn).
TEST(Perf, TemplateLayerCosts)
{
    if (!perfEnabled())
        GTEST_SKIP() << "set MF_PERF=1";
    const QString id = qEnvironmentVariable("MF_PERF_TEMPLATE", "logo-depth");
    Project p;
    const ImportOutcome logo = MediaImporter::importOne(test::media().svg, nullptr);
    p.insertMedia(0, logo.item);
    TemplateDef tpl;
    for (const TemplateDef& t : loadTemplates({}))
        if (t.id == id)
            tpl = t;
    ASSERT_FALSE(tpl.id.isEmpty());
    GeneratorInput in;
    in.media["logo"] = logo.item.id;
    const GeneratorResult r = generateVideo(tpl, in, p, nullptr);
    ASSERT_TRUE(r.ok);
    auto timeFrames = [&](const QVector<Track>& tracks) {
        RenderContext ctx;
        ctx.timeline.tracks = tracks;
        ctx.timeline.duration = r.duration;
        ctx.canvas = {1920, 1080};
        ctx.fps = {30, 1};
        ctx.media.insert(logo.item.id, MediaRef{logo.item.id, logo.item.path, {}, logo.item.type, false,
                                                logo.item.info.width, logo.item.info.height});
        Compositor comp;
        comp.render(ctx, r.duration / 2, {960, 540});
        QElapsedTimer t;
        t.start();
        for (int i = 0; i < 8; ++i)
            comp.render(ctx, r.duration / 4 + i * (r.duration / 16), {960, 540});
        return t.elapsed() / 8.0;
    };
    const double all = timeFrames(r.tracks);
    std::cout << "[ perf ] " << id.toStdString() << " at 960x540: " << all << " ms/frame" << std::endl;
    for (int ti = 0; ti < r.tracks.size(); ++ti)
        for (int ci = 0; ci < r.tracks[ti].clips.size(); ++ci) {
            QVector<Track> without = r.tracks;
            const Clip c = without[ti].clips[ci];
            without[ti].clips.removeAt(ci);
            QString what = clipKindName(c.kind);
            if (c.kind == ClipKind::Particles)
                what += " " + ParticleStyle::fromJson(c.content).preset;
            const LayerLook look = LayerLook::fromJson(c.look);
            for (const EffectRef& e : look.effects)
                what += " +" + e.type;
            if (look.is3D)
                what += " (3D)";
            std::cout << "[ perf ]   without " << what.toStdString() << ": " << timeFrames(without) << " ms" << std::endl;
        }
}
