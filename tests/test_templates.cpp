#include "BeatDetector.h"
#include "AppSettings.h"
#include "Compositor.h"
#include "ExportDialog.h"
#include "Exporter.h"
#include "RenderQueue.h"
#include "Layers.h"
#include "LogoRevealStudio.h"
#include "MainWindow.h"
#include "PlaybackEngine.h"
#include "MediaImporter.h"
#include "MotionPresets.h"
#include "Project.h"
#include "RenderContext.h"
#include "TemplateEngine.h"
#include "TestMedia.h"
#include "TemplateWizard.h"
#include "Theme.h"
#include "TimelinePanel.h"
#include "TimelineWidget.h"
#include "UndoStack.h"

#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QPainter>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

QString musicFile()
{
    const QString file = QDir(test::media().dir).filePath("beat128_long.mp3");
    if (!QFileInfo::exists(file)) {
        QProcess p;
        p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
                {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                 "aevalsrc='0.8*sin(2*PI*60*t)*exp(-25*mod(t,60/128))+0.1*sin(2*PI*440*t)':s=44100:d=40",
                 "-c:a", "libmp3lame", "-b:a", "128k", file});
        p.waitForFinished(60000);
    }
    return file;
}

QString addMedia(Project& p, const QString& path)
{
    const ImportOutcome o = MediaImporter::importOne(path, nullptr);
    EXPECT_TRUE(o.error.isEmpty()) << o.error.toStdString();
    p.insertMedia(p.mediaCount(), o.item);
    return o.item.id;
}

const TemplateDef& templateById(const QString& id)
{
    static const QVector<TemplateDef> all = loadTemplates({});
    for (const TemplateDef& t : all)
        if (t.id == id)
            return t;
    ADD_FAILURE() << "no template " << id.toStdString();
    static TemplateDef none;
    return none;
}

const Track* trackWithMostMedia(const QVector<Track>& tracks)
{
    const Track* best = nullptr;
    int bestCount = 0;
    for (const Track& t : tracks) {
        int n = 0;
        for (const Clip& c : t.clips)
            n += c.kind == ClipKind::Media && t.type == TrackType::Video;
        if (n > bestCount) {
            best = &t;
            bestCount = n;
        }
    }
    return best;
}
} // namespace

TEST(Templates, BuiltInsLoadCleanly)
{
    QStringList errors;
    const QVector<TemplateDef> all = loadTemplates({}, &errors);
    EXPECT_TRUE(errors.isEmpty()) << errors.join("\n").toStdString();
    EXPECT_GE(all.size(), 5);
    for (const char* id : {"logo-reveal", "product-ad", "social-ad", "youtube-intro", "event-slideshow"})
        EXPECT_FALSE(templateById(id).id.isEmpty()) << id;
}

TEST(Templates, UserTemplateOverridesAndBadFilesAreReported)
{
    QTemporaryDir dir;
    QFile good(QDir(dir.path()).filePath("mine.mftemplate.json"));
    good.open(QIODevice::WriteOnly);
    good.write(R"({"format":"MotionForgeTemplate","version":1,"id":"youtube-intro","name":"My Intro",
                  "slots":[],"sections":[{"duration":2,"layers":[{"kind":"solid","color":"#ff0000ff"}]}]})");
    good.close();
    QFile bad(QDir(dir.path()).filePath("broken.mftemplate.json"));
    bad.open(QIODevice::WriteOnly);
    bad.write("{ not json");
    bad.close();
    QStringList errors;
    const QVector<TemplateDef> all = loadTemplates(dir.path(), &errors);
    EXPECT_EQ(errors.size(), 1) << "broken file reported";
    bool overridden = false;
    for (const TemplateDef& t : all)
        overridden = overridden || (t.id == "youtube-intro" && t.name == "My Intro");
    EXPECT_TRUE(overridden);
}

TEST(Templates, ProductAdCutsOnTheBeat)
{
    const auto& tm = test::media();
    Project p;
    GeneratorInput in;
    in.lists["products"] = {addMedia(p, tm.png), addMedia(p, tm.video), addMedia(p, tm.svg)};
    in.texts["headline"] = "Fresh summer styles";
    in.texts["captions"] = "Light linen shirts\n\nHandmade sandals";
    in.texts["offer"] = "30% OFF";
    const QString music = addMedia(p, musicFile());
    in.media["music"] = music;
    const BeatInfo beats = detectBeats(p.findMedia(music)->path);
    ASSERT_TRUE(beats.valid());

    const TemplateDef& tpl = templateById("product-ad");
    const GeneratorResult r = generateVideo(tpl, in, p, &beats);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.scenes, 3);
    EXPECT_NEAR(r.bpm, 128, 1.5);

    // Scene clips: contiguous on one track, every cut on a detected beat.
    const Track* scenes = trackWithMostMedia(r.tracks);
    ASSERT_TRUE(scenes);
    QVector<const Clip*> sceneClips;
    for (const Clip& c : scenes->clips)
        if (c.kind == ClipKind::Media && in.lists["products"].contains(c.mediaId))
            sceneClips.push_back(&c);
    ASSERT_EQ(sceneClips.size(), 3);
    const Flicks frame = time::frameDuration(p.settings().frameRate);
    for (int i = 0; i < 3; ++i) {
        const Clip& c = *sceneClips[i];
        EXPECT_LE(std::abs(beats.nearestBeat(c.start) - c.start), frame) << "scene " << i << " starts on a beat";
        EXPECT_LE(std::abs(beats.nearestBeat(c.end()) - c.end()), frame) << "scene " << i << " ends on a beat";
        if (i > 0)
            EXPECT_EQ(sceneClips[i - 1]->end(), c.start) << "contiguous";
        const LayerLook look = LayerLook::fromJson(c.look);
        EXPECT_TRUE(look.in.active()) << "scene transition";
        EXPECT_TRUE(c.props.value(prop::ScaleX).animated() || c.props.value(prop::PosX).animated()) << "camera move";
        EXPECT_GE(c.props.value(prop::ScaleX).value, 100.0) << "cover fit";
    }
    EXPECT_NE(LayerLook::fromJson(sceneClips[0]->look).in.type, LayerLook::fromJson(sceneClips[1]->look).in.type)
        << "transitions vary";

    // Captions: present for products 1 and 3, absent for 2 (empty line).
    QStringList texts;
    for (const Track& t : r.tracks)
        for (const Clip& c : t.clips)
            if (c.kind == ClipKind::Text)
                texts << TextStyle::fromJson(c.content).text;
    EXPECT_TRUE(texts.contains("Fresh summer styles"));
    EXPECT_TRUE(texts.contains("Light linen shirts"));
    EXPECT_TRUE(texts.contains("Handmade sandals"));
    EXPECT_TRUE(texts.contains("30% OFF"));
    EXPECT_EQ(texts.count("Light linen shirts") + texts.count("Handmade sandals"), 2);

    // Music spans the whole video; colour look layer present.
    bool musicFound = false, lookFound = false;
    for (const Track& t : r.tracks)
        for (const Clip& c : t.clips) {
            if (c.mediaId == music) {
                musicFound = true;
                EXPECT_EQ(c.start, 0);
                EXPECT_EQ(c.duration, r.duration);
            }
            lookFound = lookFound || c.kind == ClipKind::Adjustment;
        }
    EXPECT_TRUE(musicFound);
    EXPECT_TRUE(lookFound);
}

TEST(Templates, WithoutMusicScenesUseTheChosenLength)
{
    Project p;
    GeneratorInput in;
    in.lists["photos"] = {addMedia(p, test::media().png), addMedia(p, test::media().png)};
    in.sceneSeconds = 2.0;
    const GeneratorResult r = generateVideo(templateById("event-slideshow"), in, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    const Track* scenes = trackWithMostMedia(r.tracks);
    ASSERT_TRUE(scenes);
    int n = 0;
    for (const Clip& c : scenes->clips)
        if (c.kind == ClipKind::Media) {
            EXPECT_EQ(c.duration, 2 * S);
            ++n;
        }
    EXPECT_EQ(n, 2);
    // title 3.5 s + 2 x 2 s + closing 3 s
    EXPECT_EQ(r.duration, time::fromSeconds(10.5));
}

TEST(Templates, MissingInputsAreExplained)
{
    Project p;
    const GeneratorResult r = generateVideo(templateById("product-ad"), {}, p, nullptr);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.error.contains("Product photos")) << r.error.toStdString();
    const GeneratorResult logo = generateVideo(templateById("logo-reveal"), {}, p, nullptr);
    EXPECT_FALSE(logo.ok);
    EXPECT_TRUE(logo.error.contains("Logo"));
}

TEST(Templates, AdaptsToOtherCanvasesAndFitsText)
{
    // The vertical social template rendered into a 16:9 project, with a very long hook.
    Project p;
    ProjectSettings s = p.settings();
    s.width = 1920;
    s.height = 1080;
    p.setSettings(s);
    GeneratorInput in;
    in.lists["clips"] = {addMedia(p, test::media().video)};
    in.texts["hook"] = "This is an extremely long hook line that would never fit on one line of a vertical video";
    const GeneratorResult r = generateVideo(templateById("social-ad"), in, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    for (const Track& t : r.tracks)
        for (const Clip& c : t.clips)
            if (c.kind == ClipKind::Text) {
                const QRectF b = layoutText(TextStyle::fromJson(c.content), 0)->bounds;
                EXPECT_LE(b.width(), 1920 * 0.9 + 1) << TextStyle::fromJson(c.content).text.toStdString();
            }
}

TEST(Templates, ApplyIsOneUndoStep)
{
    Project p;
    GeneratorInput in;
    in.media["logo"] = addMedia(p, test::media().svg);
    const QVector<Track> before = p.timeline()->tracks();
    const TemplateDef& tpl = templateById("logo-reveal");
    const GeneratorResult r = generateVideo(tpl, in, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    ASSERT_TRUE(applyGenerated(p, tpl, r));
    EXPECT_EQ(p.timeline()->duration(), time::fromSeconds(6.0));
    p.undoStack()->undo();
    EXPECT_EQ(p.timeline()->tracks(), before);
    p.undoStack()->redo();
    EXPECT_EQ(p.timeline()->duration(), time::fromSeconds(6.0));
}

TEST(Templates, EveryTemplateRendersRealFrames)
{
    const auto& tm = test::media();
    for (const TemplateDef& tpl : loadTemplates({})) {
        Project p;
        ProjectSettings s = p.settings();
        s.width = tpl.canvas.width();
        s.height = tpl.canvas.height();
        p.setSettings(s);
        GeneratorInput in;
        const QString img = addMedia(p, tm.png), vid = addMedia(p, tm.video), svg = addMedia(p, tm.svg);
        for (const TemplateSlot& slot : tpl.inputs) {
            if (slot.type == TemplateSlot::Type::MediaList)
                in.lists[slot.id] = {img, vid, img};
            else if (slot.type == TemplateSlot::Type::Image)
                in.media[slot.id] = svg;
        }
        const GeneratorResult r = generateVideo(tpl, in, p, nullptr);
        ASSERT_TRUE(r.ok) << tpl.id.toStdString() << ": " << r.error.toStdString();
        ASSERT_TRUE(applyGenerated(p, tpl, r));
        const RenderContextPtr ctx = buildRenderContext(p, {}, true);
        Compositor comp;
        const QSize out(s.width / 4, s.height / 4);
        QElapsedTimer t;
        t.start();
        int frames = 0, nonBlack = 0;
        for (double sec = 0.5; sec < time::toSeconds(r.duration); sec += 0.7, ++frames) {
            const QImage img2 = comp.render(*ctx, time::fromSeconds(sec), out);
            qint64 sum = 0;
            for (int y = 0; y < img2.height(); y += 4)
                for (int x = 0; x < img2.width(); x += 4)
                    sum += qGray(img2.pixel(x, y));
            nonBlack += sum > 0;
        }
        std::cout << "[ perf ] " << tpl.id.toStdString() << ": " << time::toSeconds(r.duration) << " s video, "
                  << double(t.elapsed()) / std::max(1, frames) << " ms/frame at 1/4\n";
        EXPECT_GE(nonBlack, frames - 1) << tpl.id.toStdString() << " shows content";
    }
}

TEST(MotionPresets, WriteExpectedKeyframes)
{
    Clip c;
    c.duration = 4 * S;
    ASSERT_TRUE(applyMotionPreset(c, "kenburns-in", QSizeF(1920, 1080)));
    EXPECT_EQ(c.value(prop::ScaleX, 0), 100.0);
    EXPECT_NEAR(c.value(prop::ScaleX, 4 * S), 112.0, 1e-9);
    ASSERT_TRUE(applyMotionPreset(c, "slide-left", QSizeF(1920, 1080)));
    EXPECT_FALSE(c.props.contains(prop::ScaleX)) << "previous motion cleared";
    EXPECT_LT(c.value(prop::PosX, 0), -1000);
    EXPECT_EQ(c.value(prop::PosX, 2 * S), 0.0);
    ASSERT_TRUE(applyMotionPreset(c, "fade", QSizeF(1920, 1080)));
    EXPECT_EQ(c.value(prop::Opacity, 0), 0.0);
    EXPECT_EQ(c.value(prop::Opacity, 2 * S), 100.0);
    EXPECT_EQ(c.value(prop::Opacity, 4 * S), 0.0);
    EXPECT_FALSE(applyMotionPreset(c, "no-such-preset", QSizeF(1920, 1080)));
    // Reversed clip: keyframes still sorted and the preset still starts at the clip start.
    Clip r;
    r.duration = 4 * S;
    r.sourceIn = 4 * S;
    r.reversed = true;
    ASSERT_TRUE(applyMotionPreset(r, "pop-in", QSizeF(1920, 1080)));
    EXPECT_NEAR(r.value(prop::ScaleX, 0), 0.0, 1e-9);
    EXPECT_NEAR(r.value(prop::ScaleX, S), 100.0, 1e-9);
}

TEST(MotionPresets, RelativeKeepsTheLayersPlacement)
{
    // A photo fitted at 48 % and placed off-centre keeps its size and place.
    Clip c;
    c.start = 2 * S;
    c.duration = 4 * S;
    c.props[prop::ScaleX].value = 48;
    c.props[prop::ScaleY].value = 48;
    c.props[prop::PosX].value = 300;
    c.props[prop::Opacity].value = 80;
    ASSERT_TRUE(applyMotionPresetRelative(c, "kenburns-in", QSizeF(1920, 1080)));
    EXPECT_NEAR(c.value(prop::ScaleX, c.start), 48.0, 1e-9);
    EXPECT_NEAR(c.value(prop::ScaleX, c.end()), 48.0 * 1.12, 1e-6);
    EXPECT_NEAR(c.value(prop::PosX, c.start), 300.0, 1e-9);
    EXPECT_NEAR(c.value(prop::Opacity, c.start + S), 80.0, 1e-9);

    // Slide-in ends at the layer's own position, not the canvas centre, and
    // keeps the remembered size (Ken Burns started at 48 %).
    ASSERT_TRUE(applyMotionPresetRelative(c, "slide-left", QSizeF(1920, 1080)));
    EXPECT_LT(c.value(prop::PosX, c.start), 300.0 - 1000);
    EXPECT_NEAR(c.value(prop::PosX, c.end()), 300.0, 1e-9);
    EXPECT_NEAR(c.value(prop::ScaleX, c.end()), 48.0, 1e-9);
    EXPECT_NEAR(c.value(prop::Opacity, c.start), 0.0, 1e-9);
    // Re-applying after an entrance (opacity 0 at the first frame) still
    // uses the remembered 80 % opacity, not 0.
    ASSERT_TRUE(applyMotionPresetRelative(c, "fade", QSizeF(1920, 1080)));
    EXPECT_NEAR(c.value(prop::Opacity, c.start + 2 * S), 80.0, 1e-9);
    EXPECT_NEAR(c.value(prop::PosX, c.start + S), 300.0, 1e-9);

    // "None" removes the movement but leaves the layer where it was.
    Clip d;
    d.duration = 2 * S;
    d.props[prop::PosY].value = -120;
    ASSERT_TRUE(applyMotionPresetRelative(d, "float", QSizeF(1920, 1080)));
    EXPECT_TRUE(d.props.value(prop::PosY).animated());
    ASSERT_TRUE(applyMotionPresetRelative(d, "none", QSizeF(1920, 1080)));
    EXPECT_FALSE(d.props.value(prop::PosY).animated());
    EXPECT_NEAR(d.value(prop::PosY, S), -120.0, 1e-9);
    EXPECT_NEAR(d.value(prop::ScaleX, S), 100.0, 1e-9);
}

TEST(TemplateWizard, RequestDrivesTheWholeAppFlow)
{
    const auto& tm = test::media();
    const QVector<TemplateDef> templates = loadTemplates({});
    TemplateWizard wizard(templates, nullptr, nullptr);
    ASSERT_TRUE(wizard.selectTemplate("event-slideshow"));
    EXPECT_FALSE(wizard.missingInputs().isEmpty()) << "photos are required";
    wizard.setFiles("photos", {tm.png, tm.video, tm.svg});
    wizard.setFiles("music", {musicFile()});
    wizard.setText("title", "Test Gala");
    EXPECT_TRUE(wizard.missingInputs().isEmpty()) << wizard.missingInputs().toStdString();

    TemplateRequest req = wizard.request();
    EXPECT_TRUE(req.newProject) << "no project open";
    EXPECT_EQ(req.canvas, QSize(1920, 1080));
    EXPECT_EQ(req.texts.value("title"), "Test Gala");
    EXPECT_EQ(req.texts.value("details"), "July 12 · Colombo") << "untouched inputs keep the template default";
    EXPECT_EQ(req.fileLists.value("photos").size(), 3);
    req.projectName = "Gala Test";
    req.canvas = QSize(1080, 1350); // portrait 4:5

    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    QElapsedTimer timer;
    timer.start();
    ASSERT_TRUE(w.createFromTemplate(req)); // imports 4 files + analyses 40 s of music (no cache yet)
    const qint64 ms = timer.elapsed();
    std::cout << "[ perf ] template -> editable timeline (import + beats + build): " << ms << " ms" << std::endl;
    EXPECT_LT(ms, 10000) << "Phase 6 exit criterion";
    Project* p = w.project();
    ASSERT_TRUE(p);
    EXPECT_EQ(p->settings().width, 1080);
    EXPECT_EQ(p->settings().height, 1350);
    EXPECT_EQ(p->mediaCount(), 4) << "3 photos/clips + music imported";
    const Flicks first = p->timeline()->duration();
    EXPECT_GT(first, 9 * S);
    EXPECT_EQ(w.engine()->duration(), first) << "engine updated at once, so playback can start immediately";

    // The music's beats are known: markers + snap points on the timeline.
    const MediaItem* music = p->findMediaByPath(musicFile());
    ASSERT_TRUE(music);
    const BeatInfo* beats = w.beatsFor(*music);
    ASSERT_TRUE(beats);
    EXPECT_NEAR(beats->bpm, 128, 1.5);
    const QVector<Flicks> snaps = w.timelinePanel()->timeline()->beatSnapPoints();
    EXPECT_GT(snaps.size(), 15);
    for (Flicks t : snaps)
        EXPECT_LE(t, first);

    // Undo gives back the previous (empty) timeline; media stay imported.
    p->undoStack()->undo();
    EXPECT_EQ(p->timeline()->duration(), 0);
    p->undoStack()->redo();
    EXPECT_EQ(p->timeline()->duration(), first);

    // Generating again into the same project reuses the library media.
    req.newProject = false;
    req.texts["title"] = "Second Take";
    ASSERT_TRUE(w.createFromTemplate(req));
    EXPECT_EQ(w.project(), p);
    EXPECT_EQ(p->mediaCount(), 4) << "no duplicate imports";
    bool found = false;
    for (const Track& t : p->timeline()->tracks())
        for (const Clip& c : t.clips)
            found = found || (c.kind == ClipKind::Text && TextStyle::fromJson(c.content).text == "Second Take");
    EXPECT_TRUE(found);

    // Missing required input: clear error, nothing changes.
    TemplateRequest bad = req;
    bad.fileLists["photos"] = {QStringLiteral("D:/definitely/not/here.png")};
    const Flicks before = p->timeline()->duration();
    EXPECT_FALSE(w.createFromTemplate(bad));
    EXPECT_EQ(p->timeline()->duration(), before);
}

// Visual check of the real widgets (only when MF_SCREENSHOTS names a folder):
// the wizard filled in, and the main window after generating a product ad.
TEST(Screenshots, TemplateWizardAndGeneratedTimeline)
{
    const QString out = qEnvironmentVariable("MF_SCREENSHOTS");
    if (out.isEmpty())
        GTEST_SKIP() << "set MF_SCREENSHOTS=<folder> to capture screenshots";
    QDir().mkpath(out);
    applyDarkTheme(*qApp); // as in the app (this test only runs on request)
    const auto& tm = test::media();
    // Demo "product photos" (procedural images, 1920x1080).
    QStringList photos;
    const QStringList sources = {"mandelbrot=s=1920x1080:maxiter=200", "testsrc2=s=1920x1080",
                                 "cellauto=s=1920x1080:rule=110", "smptehdbars=s=1920x1080"};
    for (int i = 0; i < sources.size(); ++i) {
        const QString f = QDir(tm.dir).filePath(QStringLiteral("demo_photo_%1.png").arg(i + 1));
        if (!QFileInfo::exists(f)) {
            QProcess p;
            p.start(QStringLiteral(MF_TEST_FFMPEG_EXE), {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                                                         sources[i], "-frames:v", "1", f});
            p.waitForFinished(60000);
        }
        photos << f;
    }

    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    w.resize(1600, 940);
    w.show();
    const QVector<TemplateDef> templates = loadTemplates({});
    TemplateWizard wizard(templates, nullptr, w.thumbnails(), &w);
    ASSERT_TRUE(wizard.selectTemplate("product-ad"));
    wizard.setFiles("products", photos);
    wizard.setFiles("logo", {tm.svg});
    wizard.setFiles("music", {musicFile()});
    wizard.setText("headline", "Summer Collection 2026");
    wizard.setText("captions", "Bold patterns\nBright colours\nMade to move\nClassic stripes");
    wizard.setText("offer", "30% OFF");
    wizard.show();
    for (int i = 0; i < 20; ++i)
        QCoreApplication::processEvents(), QTest::qWait(10);
    wizard.grab().save(QDir(out).filePath("wizard.png"));
    TemplateRequest req = wizard.request();
    wizard.hide();

    ASSERT_TRUE(w.createFromTemplate(req));
    for (double sec : {1.2, 5.0}) {
        QImage frame;
        const Flicks target = Flicks(sec * S);
        auto conn = QObject::connect(w.engine(), &PlaybackEngine::frameReady, &w, [&](const QImage& f, qint64 t) {
            if (std::abs(t - target) < S / 20)
                frame = f;
        });
        w.engine()->seek(target);
        QElapsedTimer t;
        t.start();
        while (frame.isNull() && t.elapsed() < 5000)
            QTest::qWait(20);
        QObject::disconnect(conn);
        EXPECT_FALSE(frame.isNull()) << "frame at " << sec << " s";
        QTest::qWait(200);
        w.grab().save(QDir(out).filePath(QStringLiteral("app_%1s.png").arg(sec)));
    }

    // Export: the dialog, the queue while rendering and when done, and a
    // frame taken from the finished MP4 by FFmpeg.
    ExportDialog dlg(buildRenderContext(*w.project(), {}, false), w.project()->settings().name, *AppSettings::global(),
                     w.renderQueue()->benchmark(), &w);
    dlg.setOutputPath(QDir(out).filePath("Product Ad.mp4"));
    dlg.show();
    QTest::qWait(300);
    dlg.grab().save(QDir(out).filePath("export_dialog.png"));
    const ExportSettings es = dlg.exportSettings();
    dlg.hide();
    const int job = w.queueExport(es, dlg.jobName());
    if (QDockWidget* qd = w.findChild<QDockWidget*>("dock.renderQueue")) {
        qd->show();
        qd->raise();
    }
    QElapsedTimer et;
    et.start();
    while (w.renderQueue()->job(job)->progress.frame < 150 && w.renderQueue()->pendingCount() > 0 && et.elapsed() < 60000)
        QTest::qWait(50);
    w.grab().save(QDir(out).filePath("export_running.png"));
    ASSERT_TRUE(w.renderQueue()->waitForIdle(180000));
    QTest::qWait(200);
    w.grab().save(QDir(out).filePath("export_done.png"));
    const RenderQueue::Job* j = w.renderQueue()->job(job);
    ASSERT_EQ(j->status, RenderQueue::Status::Done) << j->result.error.toStdString();
    QProcess ff;
    ff.start(QStringLiteral(MF_TEST_FFMPEG_EXE), {"-v", "error", "-y", "-ss", "5", "-i", j->result.path, "-frames:v", "1",
                                                  QDir(out).filePath("exported_frame_5s.png")});
    ff.waitForFinished(60000);
}

// Real-world export speed (opt-in: MF_PERF=1): a generated 1080p Product Ad
// (photos, Ken Burns, transitions, glow, text animation, colour look, music).
TEST(Perf, Export1080pTemplateVideo)
{
    if (qEnvironmentVariable("MF_PERF").isEmpty())
        GTEST_SKIP() << "set MF_PERF=1 to measure export speed";
    const auto& tm = test::media();
    QStringList photos;
    const QStringList sources = {"mandelbrot=s=1920x1080:maxiter=200", "testsrc2=s=1920x1080",
                                 "cellauto=s=1920x1080:rule=110", "smptehdbars=s=1920x1080"};
    for (int i = 0; i < sources.size(); ++i) {
        const QString f = QDir(tm.dir).filePath(QStringLiteral("demo_photo_%1.png").arg(i + 1));
        if (!QFileInfo::exists(f)) {
            QProcess p;
            p.start(QStringLiteral(MF_TEST_FFMPEG_EXE), {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                                                         sources[i], "-frames:v", "1", f});
            p.waitForFinished(60000);
        }
        photos << f;
    }
    Project p;
    GeneratorInput in;
    for (const QString& f : photos)
        in.lists["products"] << addMedia(p, f);
    in.media["logo"] = addMedia(p, tm.svg);
    in.media["music"] = addMedia(p, musicFile());
    in.texts["headline"] = "Summer Collection 2026";
    in.texts["captions"] = "Bold patterns\nBright colours\nMade to move\nClassic stripes";
    const BeatInfo beats = detectBeats(p.findMedia(in.media["music"])->path);
    const GeneratorResult r = generateVideo(templateById("product-ad"), in, p, &beats);
    ASSERT_TRUE(r.ok);
    applyGenerated(p, templateById("product-ad"), r);
    const RenderContextPtr ctx = buildRenderContext(p, {}, false);
    QTemporaryDir dir;
    for (const QString& enc : {QStringLiteral("libopenh264"), QStringLiteral("h264_qsv")}) {
        ExportSettings s;
        s.encoder = enc;
        s.outputPath = QDir(dir.path()).filePath(enc + ".mp4");
        const ExportResult e = exportVideo(*ctx, s);
        ASSERT_TRUE(e.ok) << e.error.toStdString();
        std::cout << "[ perf ] 1080p30 Product Ad, " << time::toSeconds(ctx->timeline.duration) << " s video, "
                  << e.frames << " frames with " << e.encoder.toStdString() << ": " << e.seconds << " s = "
                  << e.frames / e.seconds << " fps (" << e.bytes / 1024 / 1024 << " MB)" << std::endl;
    }
    // Rendering alone (no encoding) for comparison.
    Compositor comp;
    QElapsedTimer t;
    t.start();
    const int n = 90;
    for (int i = 0; i < n; ++i)
        comp.render(*ctx, time::frameToFlicks(i * 5, {30, 1}), {1920, 1080});
    std::cout << "[ perf ] compositor alone at 1920x1080: " << n * 1000.0 / t.elapsed() << " fps" << std::endl;
}

TEST(LogoReveal, EveryStyleAnimatesTheLogo)
{
    const QVector<TemplateDef> all = loadTemplates({});
    QVector<const TemplateDef*> styles;
    for (const TemplateDef& t : all)
        if (t.category == "Logo Reveal")
            styles.push_back(&t);
    ASSERT_GE(styles.size(), 8);
    for (QSize canvas : {QSize(1920, 1080), QSize(1080, 1920)}) {
        Project p;
        ProjectSettings ps;
        ps.width = canvas.width();
        ps.height = canvas.height();
        p.setSettings(ps);
        GeneratorInput in;
        in.media["logo"] = addMedia(p, test::media().svg);
        for (const TemplateDef* t : styles) {
            for (const char* slot : {"logo", "tagline", "accent", "background", "music"})
                EXPECT_TRUE(t->slot(slot)) << t->id.toStdString() << " has the shared input " << slot;
            const QSize size = canvas.scaled(QSize(320, 320), Qt::KeepAspectRatio);
            const QVector<QImage> frames = renderTemplatePreview(*t, in, p, size, 6);
            ASSERT_EQ(frames.size(), 6) << t->id.toStdString();
            int different = 0;
            for (int i = 1; i < frames.size(); ++i)
                different += frames[i] != frames[i - 1];
            EXPECT_GE(different, 3) << t->id.toStdString() << " animates";
            // The logo (a blue rounded box in the test SVG) appears in the middle part.
            bool blue = false;
            for (const QImage& f : frames)
                for (int y = f.height() / 4; y < f.height() * 3 / 4 && !blue; y += 2)
                    for (int x = f.width() / 4; x < f.width() * 3 / 4 && !blue; x += 2) {
                        const QColor c = f.pixelColor(x, y);
                        blue = c.blue() > 150 && c.red() < 140 && c.blue() - c.red() > 60;
                    }
            EXPECT_TRUE(blue) << t->id.toStdString() << " shows the logo (" << canvas.width() << "x" << canvas.height() << ")";
        }
        // No logo: nothing to preview (required input).
        EXPECT_TRUE(renderTemplatePreview(*styles.first(), {}, p, {160, 90}, 3).isEmpty());
    }
}

TEST(LogoReveal, StudioPreviewsAndCreatesTheVideo)
{
    QTemporaryDir dir;
    const QVector<TemplateDef> all = loadTemplates({});
    LogoRevealStudio studio(all, nullptr, dir.path());
    ASSERT_GE(studio.styleCount(), 8);
    EXPECT_EQ(studio.waitForPreviews(60000), studio.styleCount()) << "every style previews (sample logo)";
    studio.setLogo(test::media().svg);
    studio.setTagline("Made in Sri Lanka");
    ASSERT_TRUE(studio.selectStyle("logo-neon"));
    EXPECT_EQ(studio.waitForPreviews(60000), studio.styleCount()) << "re-rendered with the real logo";
    const TemplateRequest req = studio.request();
    EXPECT_EQ(req.tpl.id, "logo-neon");
    EXPECT_EQ(req.texts.value("tagline"), "Made in Sri Lanka");
    EXPECT_EQ(req.files.value("logo"), test::media().svg);
    EXPECT_TRUE(req.newProject);

    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.createFromTemplate(req));
    bool logoOnTimeline = false, tagline = false;
    for (const Track& t : w.project()->timeline()->tracks())
        for (const Clip& c : t.clips) {
            if (const MediaItem* m = w.project()->findMedia(c.mediaId))
                logoOnTimeline = logoOnTimeline || QFileInfo(m->path) == QFileInfo(test::media().svg);
            tagline = tagline || (c.kind == ClipKind::Text && TextStyle::fromJson(c.content).text == "Made in Sri Lanka");
        }
    EXPECT_TRUE(logoOnTimeline);
    EXPECT_TRUE(tagline);
}

TEST(Screenshots, LogoRevealStudio)
{
    const QString out = qEnvironmentVariable("MF_SCREENSHOTS");
    if (out.isEmpty())
        GTEST_SKIP() << "set MF_SCREENSHOTS=<folder> to capture screenshots";
    applyDarkTheme(*qApp);
    // A demo logo: gradient badge + wordmark on transparent background.
    const QString logo = QDir(out).filePath("demo_logo.png");
    {
        QImage img(900, 360, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient g(0, 0, 300, 300);
        g.setColorAt(0, QColor(0x4d, 0xab, 0xf7));
        g.setColorAt(1, QColor(0x9b, 0x5d, 0xe5));
        p.setBrush(g);
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(20, 30, 300, 300), 70, 70);
        QFont f("Segoe UI");
        f.setPixelSize(190);
        f.setWeight(QFont::Black);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(QRectF(20, 30, 300, 300), Qt::AlignCenter, "S");
        f.setPixelSize(150);
        p.setFont(f);
        p.drawText(QRectF(350, 0, 560, 360), Qt::AlignVCenter | Qt::AlignLeft, "SKY");
        p.end();
        img.save(logo);
    }
    const QVector<TemplateDef> all = loadTemplates({});
    Project p;
    GeneratorInput in;
    in.media["logo"] = addMedia(p, logo);
    in.texts["tagline"] = "Technology for everyone";
    const QSize cell(480, 270);
    QVector<const TemplateDef*> styles;
    for (const TemplateDef& t : all)
        if (t.category == "Logo Reveal")
            styles.push_back(&t);
    QImage sheet(3 * cell.width(), int(styles.size()) * cell.height(), QImage::Format_RGB32);
    QPainter sp(&sheet);
    for (int i = 0; i < styles.size(); ++i) {
        const QVector<QImage> f = renderTemplatePreview(*styles[i], in, p, cell, 9);
        for (int k = 0; k < 3 && f.size() == 9; ++k)
            sp.drawImage(QPoint(k * cell.width(), i * cell.height()), f[2 + k * 3]);
        sp.setPen(Qt::white);
        sp.drawText(QPoint(8, i * cell.height() + 18), styles[i]->name);
    }
    sp.end();
    sheet.save(QDir(out).filePath("logo_styles.png"));

    LogoRevealStudio studio(all, nullptr, out);
    studio.setLogo(logo);
    studio.setTagline("Technology for everyone");
    studio.show();
    studio.waitForPreviews(60000);
    QTest::qWait(700);
    studio.grab().save(QDir(out).filePath("logo_studio.png"));
}

TEST(TemplateWizard, GalleryShowsARenderedThumbnailForEveryTemplate)
{
    const QVector<TemplateDef> templates = loadTemplates({});
    TemplateWizard wizard(templates, nullptr, nullptr);
    EXPECT_EQ(wizard.waitForThumbnails(120000), int(templates.size()));
}
