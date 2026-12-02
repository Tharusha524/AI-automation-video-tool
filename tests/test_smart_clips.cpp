// Smart clip choice: ordering, CLIP, and the generator / app using the best moments.
#include "AiService.h"
#include "AppSettings.h"
#include "AutoEditShow.h"
#include "ClipAnalysis.h"
#include "LayerContent.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "Project.h"
#include "SmartClips.h"
#include "TemplateEngine.h"
#include "TemplateWizard.h"
#include "TestMedia.h"
#include "TextTokenizers.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QProcess>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;
const QString kClipDir = QStringLiteral("D:/devtools/models/clip");

// Same video as test_moments.cpp: 0-2 s blurry, 2-4 s sharp and steady,
// 4-6 s another shot (shaky), 6-8 s dark.
QString momentsVideo()
{
    const QString f = QDir(test::media().dir).filePath("moments_8s.mp4");
    if (!QFileInfo::exists(f)) {
        QProcess p;
        p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
                {"-hide_banner", "-loglevel", "error", "-y",
                 "-f", "lavfi", "-i", "testsrc2=s=320x240:r=25:d=2",
                 "-f", "lavfi", "-i", "testsrc2=s=320x240:r=25:d=2",
                 "-f", "lavfi", "-i", "testsrc=s=400x300:r=25:d=2",
                 "-f", "lavfi", "-i", "testsrc2=s=320x240:r=25:d=2",
                 "-filter_complex",
                 "[0]gblur=sigma=6[a];"
                 "[2]crop=320:240:x='40+30*sin(n*1.7)':y='30+25*cos(n*2.3)'[c];"
                 "[3]lutrgb=r=val*0.12:g=val*0.12:b=val*0.12[d];"
                 "[a][1][c][d]concat=n=4:v=1:a=0,format=yuv420p",
                 "-c:v", "libopenh264", "-b:v", "1500k", f});
        p.waitForFinished(120000);
    }
    return f;
}

QVector<float> unit(std::initializer_list<float> v)
{
    QVector<float> e(v);
    double n = 0;
    for (float x : e)
        n += x * x;
    for (float& x : e)
        x = float(x / std::sqrt(n));
    return e;
}

ClipAnalysis fake(double quality, QVector<float> emb = {})
{
    ClipAnalysis a;
    a.valid = true;
    a.quality = quality;
    a.embedding = emb;
    return a;
}

// Slideshow template: one scene of 1.5 s per clip.
TemplateDef slideshow()
{
    const QByteArray json = R"({"format":"MotionForgeTemplate","version":1,"id":"t-moments","name":"Moments",
        "slots":[{"id":"clips","type":"media-list","label":"Clips","required":true}],
        "sections":[{"name":"body","repeat":"clips","sceneDuration":1.5,
                     "layers":[{"kind":"media","layer":0,"media":"{{item}}"}]}]})";
    return TemplateDef::fromJson(QJsonDocument::fromJson(json).object(), nullptr);
}

QString addMediaTo(Project& p, const QString& path)
{
    const ImportOutcome o = MediaImporter::importOne(path, nullptr);
    EXPECT_TRUE(o.error.isEmpty()) << o.error.toStdString();
    p.insertMedia(p.mediaCount(), o.item);
    return o.item.id;
}

Clip firstMedia(const GeneratorResult& g)
{
    for (const Track& t : g.tracks)
        for (const Clip& c : t.clips)
            if (c.kind == ClipKind::Media && t.type == TrackType::Video)
                return c;
    return Clip{};
}
} // namespace

TEST(SmartClips, OrderSkipsDuplicatesAndBadClips)
{
    QHash<QString, ClipAnalysis> a;
    a["beach1"] = fake(0.8, unit({1, 0.1f, 0}));
    a["beach2"] = fake(0.6, unit({1, 0.5f, 0.3f}));        // similar to beach1, not a copy
    a["beach1copy"] = fake(0.7, unit({1, 0.1f, 0.001f})); // near-identical to beach1
    a["party1"] = fake(0.9, unit({0, 1, 0}));
    a["party2"] = fake(0.5, unit({0.3f, 1, 0.4f}));
    a["blurry"] = fake(0.1, unit({0, 0, 1}));
    a["food"] = fake(0.85, unit({0.2f, 0.2f, 1}));
    const SmartOrderResult r =
        smartOrder({"beach1", "beach2", "beach1copy", "party1", "party2", "blurry", "food", "beach1"}, a);
    EXPECT_TRUE(r.skipped.contains("beach1copy")) << "near-duplicate left out";
    EXPECT_TRUE(r.skipped.contains("blurry")) << "bad clip left out";
    EXPECT_EQ(r.ids.count("beach1"), 1) << "the same clip only once";
    ASSERT_EQ(r.ids.size(), 5);
    EXPECT_EQ(r.ids.first(), "party1") << "best first";
    EXPECT_EQ(r.ids.last(), "food") << "strong ending";
    EXPECT_EQ(r.ids[1], "party2") << "similar shots together";
    EXPECT_EQ(std::abs(r.ids.indexOf("beach1") - r.ids.indexOf("beach2")), 1);
    // Few clips: nothing bad is left out (the video needs them).
    EXPECT_EQ(smartOrder({"blurry", "beach1", "party1"}, a).ids.size(), 3);
    // Two clips: the better one first.
    EXPECT_EQ(smartOrder({"blurry", "beach1"}, a).ids, QStringList({"beach1", "blurry"}));
    // Order off: only skipping.
    SmartOrderOptions keepOrder;
    keepOrder.reorder = false;
    EXPECT_EQ(smartOrder({"beach2", "party2", "food", "beach1"}, a, keepOrder).ids,
              QStringList({"beach2", "party2", "food", "beach1"}));
}

TEST(AiText, ClipTokenizerMatchesTheReference)
{
    QFile f(QDir(kClipDir).filePath("clip_test.json"));
    if (!f.open(QIODevice::ReadOnly))
        GTEST_SKIP() << "CLIP model not installed";
    const QJsonObject ref = QJsonDocument::fromJson(f.readAll()).object();
    ClipBpe tok;
    QString err;
    ASSERT_TRUE(tok.load(QDir(kClipDir).filePath("vocab.json"), QDir(kClipDir).filePath("merges.txt"), &err))
        << err.toStdString();
    const QJsonObject ids = ref.value("ids").toObject();
    ASSERT_GE(ids.size(), 5);
    for (auto it = ids.begin(); it != ids.end(); ++it) {
        QStringList want, got;
        for (const QJsonValue& v : it.value().toArray())
            want << QString::number(v.toInteger());
        for (qint64 id : tok.encode(it.key()))
            got << QString::number(id);
        EXPECT_EQ(got.join(' ').toStdString(), want.join(' ').toStdString()) << it.key().toStdString();
    }
}

TEST(AiPlugin, ClipUnderstandsPictures)
{
    AiService ai;
    QFile f(QDir(kClipDir).filePath("clip_test.json"));
    if (!ai.supportsClip() || !f.open(QIODevice::ReadOnly))
        GTEST_SKIP() << "AI plugin or CLIP model not available";
    const QJsonObject ref = QJsonDocument::fromJson(f.readAll()).object();
    auto refVec = [](const QJsonArray& a) {
        QVector<float> v;
        double n = 0;
        for (const QJsonValue& x : a) {
            v << float(x.toDouble());
            n += x.toDouble() * x.toDouble();
        }
        for (float& x : v)
            x = float(x / std::sqrt(n));
        return v;
    };
    // Same numbers as the Python reference run of the same model.
    const QJsonObject texts = ref.value("text_embeds").toObject();
    for (auto it = texts.begin(); it != texts.end(); ++it) {
        QString err;
        const QVector<float> e = ai.clipTextEmbedding(kClipDir, it.key(), &err);
        ASSERT_EQ(e.size(), 512) << err.toStdString();
        EXPECT_GT(similarity(e, refVec(it.value().toArray())), 0.999) << it.key().toStdString();
    }
    const QImage beach(QDir(kClipDir).filePath("clip_test.png"));
    ASSERT_FALSE(beach.isNull());
    const QVector<float> img = ai.clipImageEmbedding(kClipDir, beach);
    ASSERT_EQ(img.size(), 512);
    // (Qt's resize differs slightly from PIL's bicubic.)
    EXPECT_GT(similarity(img, refVec(ref.value("image_embed").toArray())), 0.97);
    // It understands: a beach-like picture vs a page of text.
    QImage doc(400, 300, QImage::Format_RGB32);
    doc.fill(Qt::white);
    {
        QPainter p(&doc);
        p.setPen(Qt::black);
        QFont font = p.font();
        font.setPixelSize(16);
        p.setFont(font);
        for (int i = 0; i < 14; ++i)
            p.drawText(20, 24 + i * 20, QStringLiteral("The quarterly report shows revenue and costs for each region."));
    }
    const QVector<float> docE = ai.clipImageEmbedding(kClipDir, doc);
    const QVector<float> tBeach = ai.clipTextEmbedding(kClipDir, "a photo of a beach and the sea");
    const QVector<float> tDoc = ai.clipTextEmbedding(kClipDir, "a page of printed text");
    EXPECT_GT(similarity(img, tBeach), similarity(img, tDoc));
    EXPECT_GT(similarity(docE, tDoc), similarity(docE, tBeach));
    EXPECT_LT(similarity(img, docE), 0.9) << "different pictures, different descriptions";
}

TEST(Moments, GeneratedVideoUsesTheBestMoments)
{
    Project p;
    const QString id = addMediaTo(p, momentsVideo());
    const TemplateDef tpl = slideshow();
    ASSERT_FALSE(tpl.id.isEmpty());
    GeneratorInput in;
    in.lists["clips"] = {id};
    in.beatSync = false;
    // Without analysis: the old fixed rule (skip 10 %) lands in the blurry part.
    GeneratorResult r = generateVideo(tpl, in, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_LT(firstMedia(r).sourceIn, 2 * S);
    // With analysis: the sharp, steady part.
    in.moments[id] = analyseClip(p.findMedia(id)->path, true);
    r = generateVideo(tpl, in, p, nullptr);
    ASSERT_TRUE(r.ok);
    const Clip c = firstMedia(r);
    EXPECT_GE(c.sourceIn, 2 * S - S / 10);
    EXPECT_LE(c.sourceIn + c.duration, 4 * S + S / 10) << "start " << time::toSeconds(c.sourceIn);
}

TEST(MainWindow, CreateVideoPicksBestMomentsAndOrdersClips)
{
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    TemplateRequest req;
    req.tpl = slideshow();
    // A dark, blurry clip and the mixed clip (whose best part is sharp and steady).
    const QString dark = QDir(test::media().dir).filePath("moments_dark.mp4");
    if (!QFileInfo::exists(dark)) {
        QProcess pr;
        pr.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
                 {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=320x240:r=25:d=3", "-vf",
                  "lutrgb=r=val*0.1:g=val*0.1:b=val*0.1,gblur=sigma=4,format=yuv420p", "-c:v", "libopenh264", dark});
        pr.waitForFinished(60000);
    }
    req.fileLists["clips"] = {dark, momentsVideo()};
    req.beatSync = false;
    req.bestMoments = true;
    req.smartOrder = true;
    req.projectName = "Smart";
    req.canvas = QSize(640, 360);
    ASSERT_TRUE(w.createFromTemplate(req));
    QVector<Clip> clips;
    for (const Track& t : w.project()->timeline()->tracks())
        if (t.type == TrackType::Video)
            for (const Clip& c : t.clips)
                if (c.kind == ClipKind::Media)
                    clips << c;
    ASSERT_EQ(clips.size(), 2) << "with only a few clips nothing is left out";
    std::sort(clips.begin(), clips.end(), [](const Clip& a, const Clip& b) { return a.start < b.start; });
    const MediaItem* first = w.project()->findMedia(clips[0].mediaId);
    ASSERT_TRUE(first);
    EXPECT_TRUE(first->path.endsWith("moments_8s.mp4")) << "the better clip comes first";
    EXPECT_GE(clips[0].sourceIn, 2 * S - S / 10) << "and from its best part";
    // The analysis is cached: the second time is instant.
    QElapsedTimer t;
    t.start();
    const QHash<QString, ClipAnalysis> again = w.analyseClips({clips[0].mediaId, clips[1].mediaId}, false);
    EXPECT_EQ(again.size(), 2);
    EXPECT_LT(t.elapsed(), 500);
}

// ---------------------------------------------------------------- "look for" (semantic moments)
#include "FrameWriter.h"

namespace {
QImage beachPicture(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int n = int((x * 7919 + y * 104729) % 31) - 15; // texture (a sharp, real-looking picture)
            const QColor c = y < h * 2 / 5 ? QColor(120, 180, 240) : y < h * 3 / 5 ? QColor(30, 90, 170) : QColor(230, 210, 160);
            img.setPixel(x, y, qRgb(std::clamp(c.red() + n, 0, 255), std::clamp(c.green() + n, 0, 255), std::clamp(c.blue() + n, 0, 255)));
        }
    return img;
}

QImage documentPicture(int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setPen(Qt::black);
    QFont f = p.font();
    f.setPixelSize(h / 18);
    p.setFont(f);
    for (int i = 0; i < 14; ++i)
        p.drawText(w / 20, h / 12 + i * h / 16, QStringLiteral("The quarterly report shows revenue and costs per region."));
    return img;
}

// 0-3 s beach, 3-6 s blurry text page, 6-9 s sharp text page, 9-12 s beach.
QString lookForVideo()
{
    const QString f = QDir(test::media().dir).filePath("look_for_12s.mov");
    if (QFileInfo::exists(f))
        return f;
    const QImage beach = beachPicture(480, 270), doc = documentPicture(480, 270);
    const QImage blurry = doc.scaled(48, 27, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                              .scaled(480, 270, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    FrameWriter w;
    QString err;
    if (!w.open(f, QSize(480, 270), {10, 1}, false, &err))
        return {};
    for (int i = 0; i < 120; ++i)
        w.write(i < 30 ? beach : i < 60 ? blurry : i < 90 ? doc : beach, &err);
    return w.finish(&err) ? f : QString();
}
} // namespace

TEST(MainWindow, LookForPicksTheMomentThatShowsIt)
{
    const QString clipModel = QDir(kClipDir).filePath("vision_model_quantized.onnx");
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().supportsClip() || !QFileInfo::exists(clipModel))
        GTEST_SKIP() << "AI plugin or CLIP model not available";
    const QString before = AppSettings::global()->aiModelPath("clip");
    AppSettings::global()->setAiModelPath("clip", clipModel);
    const QString video = lookForVideo();
    ASSERT_FALSE(video.isEmpty());

    TemplateRequest req;
    req.tpl = slideshow();
    req.fileLists["clips"] = {video};
    req.beatSync = false;
    req.bestMoments = true;
    req.lookFor = "a page of printed text";
    req.projectName = "LookFor";
    req.canvas = QSize(640, 360);
    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(w.createFromTemplate(req));
    std::cout << "[ perf ] 12 s clip analysed + described (CLIP, 1 frame/s) and generated in " << t.elapsed() << " ms"
              << std::endl;
    const Clip* c = nullptr;
    for (const Track& tr : w.project()->timeline()->tracks())
        for (const Clip& cl : tr.clips)
            if (cl.kind == ClipKind::Media && tr.type == TrackType::Video)
                c = &cl;
    ASSERT_TRUE(c);
    // The sharp text page (6-9 s), not the blurry one (3-6 s) and not the beach.
    EXPECT_GE(c->sourceIn, 6 * S - S / 4) << "start " << time::toSeconds(c->sourceIn);
    EXPECT_LE(c->sourceIn + c->duration, 9 * S + S / 4);

    // Looking for the beach instead picks a beach part.
    req.lookFor = "a beach and the sea";
    ASSERT_TRUE(w.createFromTemplate(req));
    for (const Track& tr : w.project()->timeline()->tracks())
        for (const Clip& cl : tr.clips)
            if (cl.kind == ClipKind::Media && tr.type == TrackType::Video)
                c = &cl;
    const double start = time::toSeconds(c->sourceIn);
    EXPECT_TRUE(start + 1.5 <= 3.25 || start >= 8.75) << "start " << start;
    AppSettings::global()->setAiModelPath("clip", before);
}

// ---------------------------------------------------------------- story order
namespace {
QVector<double> roles(double est, double intro, double act, double react, double detail, double end)
{
    return {est, intro, act, react, detail, end};
}
} // namespace

TEST(Story, PlanFollowsTheRoles)
{
    QHash<QString, ClipAnalysis> a;
    for (const char* id : {"wide", "face", "run", "run2", "cheer", "hands", "sunset"})
        a[id] = fake(0.7);
    a["run2"].quality = 0.4;
    const QHash<QString, QVector<double>> s = {
        {"wide", roles(0.7, 0.1, 0.05, 0.05, 0.05, 0.05)},  {"face", roles(0.1, 0.6, 0.1, 0.1, 0.05, 0.05)},
        {"run", roles(0.05, 0.1, 0.7, 0.05, 0.05, 0.05)},   {"run2", roles(0.05, 0.1, 0.6, 0.1, 0.1, 0.05)},
        {"cheer", roles(0.05, 0.1, 0.1, 0.65, 0.05, 0.05)}, {"hands", roles(0.05, 0.05, 0.1, 0.05, 0.7, 0.05)},
        {"sunset", roles(0.2, 0.05, 0.05, 0.05, 0.05, 0.6)}};
    const QStringList shuffled = {"hands", "sunset", "run2", "cheer", "wide", "run", "face"};
    StoryPlan p = planStory(shuffled, a, s, "Events");
    EXPECT_EQ(p.ids(), QStringList({"wide", "face", "run", "run2", "cheer", "hands", "sunset"}));
    EXPECT_EQ(p.clips.first().role, StoryRole::Establishing);
    EXPECT_EQ(p.clips.last().role, StoryRole::Ending);
    const auto w = p.weights();
    EXPECT_GT(w.value("run"), w.value("hands")) << "action gets more time than a detail";
    EXPECT_GE(w.value("hands"), 0.75);
    EXPECT_LE(w.value("run"), 1.5);
    // Advertising shows the details before the action.
    p = planStory(shuffled, a, s, "Advertising");
    EXPECT_LT(p.ids().indexOf("hands"), p.ids().indexOf("run"));
    // Two clips: no forced opening / ending, roles still order them.
    p = planStory({"sunset", "wide"}, a, s, "Events");
    EXPECT_EQ(p.ids(), QStringList({"wide", "sunset"}));
}

TEST(Story, SceneLengthsFollowImportance)
{
    Project p;
    const QString a = addMediaTo(p, test::media().png), b = addMediaTo(p, test::media().svg);
    GeneratorInput in;
    in.lists["clips"] = {a, b};
    in.beatSync = false;
    in.sceneWeights = {{a, 1.5}, {b, 0.75}};
    const GeneratorResult r = generateVideo(slideshow(), in, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    QVector<Clip> clips;
    for (const Track& t : r.tracks)
        for (const Clip& c : t.clips)
            if (c.kind == ClipKind::Media && t.type == TrackType::Video)
                clips << c;
    ASSERT_EQ(clips.size(), 2);
    std::sort(clips.begin(), clips.end(), [](const Clip& x, const Clip& y) { return x.start < y.start; });
    EXPECT_NEAR(time::toSeconds(clips[0].duration), 2.25, 0.05);
    EXPECT_NEAR(time::toSeconds(clips[1].duration), 1.125, 0.05);
    // With music: whole bars.
    BeatInfo beats;
    beats.bpm = 120;
    beats.beatsPerBar = 4;
    for (int i = 0; i < 64; ++i)
        beats.beats << Flicks(i) * S / 2;
    in.beatSync = true;
    in.sceneSeconds = 2.0; // 4 beats = 1 bar
    in.sceneWeights = {{a, 1.5}, {b, 1.0}};
    const GeneratorResult rb = generateVideo(slideshow(), in, p, &beats);
    ASSERT_TRUE(rb.ok);
    clips.clear();
    for (const Track& t : rb.tracks)
        for (const Clip& c : t.clips)
            if (c.kind == ClipKind::Media && t.type == TrackType::Video)
                clips << c;
    std::sort(clips.begin(), clips.end(), [](const Clip& x, const Clip& y) { return x.start < y.start; });
    const double beatsA = time::toSeconds(clips[0].duration) / 0.5, beatsB = time::toSeconds(clips[1].duration) / 0.5;
    EXPECT_NEAR(std::fmod(beatsA, 4.0), 0.0, 0.05) << beatsA << " beats: whole bars";
    EXPECT_GT(beatsA, beatsB);
}

TEST(MainWindow, StoryOpensWithTheWideShot)
{
    const QString clipModel = QDir(kClipDir).filePath("vision_model_quantized.onnx");
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().supportsClip() || !QFileInfo::exists(clipModel))
        GTEST_SKIP() << "AI plugin or CLIP model not available";
    const QString before = AppSettings::global()->aiModelPath("clip");
    AppSettings::global()->setAiModelPath("clip", clipModel);
    QTemporaryDir dir;
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Story.mfproj")));
    Project* p = w.project();
    // Two text pages and a real landscape photo (a Windows 10 wallpaper:
    // mountains at night; read in place, not copied into the project).
    const QString beach = QStringLiteral("C:/Windows/Web/Wallpaper/Theme1/img13.jpg");
    if (!QFileInfo::exists(beach)) {
        AppSettings::global()->setAiModelPath("clip", before);
        GTEST_SKIP() << "Windows sample wallpaper not found";
    }
    const QString doc1 = QDir(dir.path()).filePath("doc1.png"), doc2 = QDir(dir.path()).filePath("doc2.png");
    ASSERT_TRUE(documentPicture(640, 360).save(doc1));
    ASSERT_TRUE(documentPicture(640, 360).mirrored(true, false).save(doc2));
    const QStringList ids = {addMediaTo(*p, doc1), addMediaTo(*p, doc2), addMediaTo(*p, beach)};
    const QHash<QString, ClipAnalysis> an = w.analyseClips(ids, true);
    ASSERT_EQ(an.size(), 3);
    const StoryPlan plan = w.planClipStory(ids, an, "Travel");
    ASSERT_EQ(plan.clips.size(), 3);
    EXPECT_EQ(plan.clips.first().id, ids[2]) << "the wide landscape opens the story";
    EXPECT_EQ(plan.clips.first().role, StoryRole::Establishing);
    for (const StoryClip& c : plan.clips)
        std::cout << "[ info ] " << storyRoleName(c.role).toStdString() << " " << c.importance << " "
                  << (c.id == ids[2] ? "landscape" : "text page") << std::endl;
    AppSettings::global()->setAiModelPath("clip", before);
}

// ---------------------------------------------------------------- Auto Edit
TEST(AutoEdit, ChoosesTheStyleFromTheClips)
{
    const QHash<QString, double> people = {{"event", 0.8}, {"product", 0.2}};
    const QHash<QString, double> food = {{"event", 0.1}, {"product", 0.9}};
    EXPECT_EQ(chooseAutoStyle({people, people, food}, 0, 3, 0).templateId, "event-slideshow");
    EXPECT_EQ(chooseAutoStyle({food, food, people}, 0, 3, 0).templateId, "product-ad");
    EXPECT_EQ(chooseAutoStyle({}, 0, 3, 0).templateId, "event-slideshow") << "no AI: the general style";
    EXPECT_EQ(chooseAutoStyle({food}, 2, 3, 0).templateId, "social-ad") << "mostly vertical clips";
    EXPECT_EQ(chooseAutoStyle({food}, 1, 3, 0).templateId, "product-ad");
    EXPECT_EQ(chooseAutoStyle({people}, 0, 3, 2).templateId, "social-ad") << "vertical asked for";
    EXPECT_EQ(chooseAutoStyle({people}, 3, 3, 1).templateId, "event-slideshow") << "landscape asked for";
}

namespace {
QStringList timelineTexts(Project* p)
{
    QStringList texts;
    for (const Track& t : p->timeline()->tracks())
        for (const Clip& c : t.clips)
            if (c.kind == ClipKind::Text)
                texts << TextStyle::fromJson(c.content).text;
    return texts;
}
int timelineMediaClips(Project* p)
{
    int n = 0;
    for (const Track& t : p->timeline()->tracks())
        if (t.type == TrackType::Video)
            for (const Clip& c : t.clips)
                n += c.kind == ClipKind::Media;
    return n;
}
} // namespace

TEST(MainWindow, AutoEditMakesAVideoFromClips)
{
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    QTemporaryDir dir;
    const QString photo = QDir(dir.path()).filePath("beach.png");
    ASSERT_TRUE(beachPicture(640, 360).save(photo));
    AutoEditRequest r;
    r.files = {momentsVideo(), photo};
    r.title = QStringLiteral("Our Trip");
    r.format = 1; // landscape
    ASSERT_TRUE(w.autoEdit(r));
    Project* p = w.project();
    ASSERT_TRUE(p);
    EXPECT_GT(p->timeline()->duration(), 3 * S);
    EXPECT_EQ(timelineMediaClips(p), 2) << "both clips are used";
    const QStringList texts = timelineTexts(p);
    EXPECT_TRUE(texts.contains("Our Trip")) << texts.join(" | ").toStdString();
    for (const QString& sample : {"Summer Gala 2026", "July 12 · Colombo", "50% OFF", "Thank you for being part of it"})
        EXPECT_FALSE(texts.contains(sample)) << "made-up sample text: " << sample.toStdString();
    EXPECT_EQ(p->settings().width, 1920);
    EXPECT_EQ(p->settings().height, 1080);
    const QString path = p->filePath();
    // Vertical, no title: starts on the pictures (no blank title card).
    AutoEditRequest v = r;
    v.title.clear();
    v.format = 2;
    ASSERT_TRUE(w.autoEdit(v));
    EXPECT_NE(w.project()->filePath(), path) << "a filled project is not overwritten";
    EXPECT_EQ(w.lastAutoEditStyle(), "social-ad");
    EXPECT_EQ(w.project()->settings().width, 1080);
    EXPECT_EQ(w.project()->settings().height, 1920);
    EXPECT_EQ(timelineMediaClips(w.project()), 2);
    for (const QString& t : timelineTexts(w.project()))
        EXPECT_TRUE(t.trimmed().isEmpty() == false);
    bool pictureAtStart = false;
    for (const Track& t : w.project()->timeline()->tracks())
        for (const Clip& c : t.clips)
            pictureAtStart = pictureAtStart || (c.kind == ClipKind::Media && c.start < S / 2);
    EXPECT_TRUE(pictureAtStart) << "the video opens on a clip";
    QFile::remove(path);
    QFile::remove(w.project()->filePath());
}

TEST(MainWindow, AutoEditStyleFromRealPictures)
{
    const QString clipModel = QDir(kClipDir).filePath("vision_model_quantized.onnx");
    const QString landscape = QStringLiteral("C:/Windows/Web/Wallpaper/Theme1/img13.jpg");
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().supportsClip() || !QFileInfo::exists(clipModel) || !QFileInfo::exists(landscape))
        GTEST_SKIP() << "AI plugin, CLIP model or Windows sample wallpaper not available";
    const QString before = AppSettings::global()->aiModelPath("clip");
    AppSettings::global()->setAiModelPath("clip", clipModel);
    AutoEditRequest r;
    r.files = {landscape, momentsVideo()};
    const bool ok = w.autoEdit(r);
    AppSettings::global()->setAiModelPath("clip", before);
    ASSERT_TRUE(ok);
    EXPECT_EQ(w.lastAutoEditStyle(), "event-slideshow") << "a landscape trip is not a product ad";
    EXPECT_EQ(timelineMediaClips(w.project()), 2);
    QFile::remove(w.project()->filePath());
}

TEST(AutoEdit, ReplayBuildsTheEditStepByStep)
{
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    QTemporaryDir dir;
    const QString photo = QDir(dir.path()).filePath("beach.png");
    ASSERT_TRUE(beachPicture(640, 360).save(photo));
    AutoEditRequest r;
    r.files = {momentsVideo(), photo};
    r.title = QStringLiteral("Our Trip");
    r.format = 1;
    ASSERT_TRUE(w.autoEdit(r));
    const QVector<Track> finished = w.project()->timeline()->tracks();
    const QVector<EditAction> steps = replayEdit(finished, *w.project(), 0);
    ASSERT_GE(steps.size(), 3);
    EXPECT_EQ(steps.last().after, finished) << "the last step is the finished edit";
    int before = 0;
    bool clip1 = false, title = false;
    for (const EditAction& a : steps) {
        int n = 0;
        for (const Track& t : a.after)
            n += int(t.clips.size());
        EXPECT_GE(n, before) << "each step adds to the edit";
        before = n;
        clip1 = clip1 || (a.caption.startsWith("Clip ") && a.caption.contains(": moments_8s.mp4 (best part"));
        title = title || a.caption.startsWith(QStringLiteral("Text “Our Trip”"));
        std::cout << "[ step ] " << a.caption.toStdString() << std::endl;
    }
    EXPECT_TRUE(clip1);
    EXPECT_TRUE(title);
    // Many clips: at most maxEach single steps per kind.
    EXPECT_LE(replayEdit(finished, *w.project(), 0, 1).size(), steps.size());
    QFile::remove(w.project()->filePath());
}

TEST(AutoEdit, ClipNotesSayWhatWasFound)
{
    ClipAnalysis a = analyseClip(momentsVideo(), true);
    ASSERT_TRUE(a.valid);
    Clip sharp;
    sharp.sourceIn = 2 * S;
    sharp.duration = 2 * S;
    const QStringList good = clipNotes(a, true, &sharp, {}, "Action");
    for (const QString& l : good)
        std::cout << "[ note ] " << l.toStdString() << std::endl;
    EXPECT_TRUE(good.contains(QStringLiteral("✓ Sharp")));
    EXPECT_TRUE(good.contains(QStringLiteral("✓ Best part: 0:02-0:04")));
    EXPECT_TRUE(good.contains(QStringLiteral("• Story: Action")));
    Clip dark;
    dark.sourceIn = 6 * S + S / 4;
    dark.duration = S + S / 2;
    EXPECT_TRUE(clipNotes(a, true, &dark, {}, {}).contains(QStringLiteral("✗ Too dark or too bright")));
    EXPECT_TRUE(clipNotes(a, true, nullptr, "blurry, dark or shaky", {}).contains(QStringLiteral("✗ Left out: blurry, dark or shaky")));
}

TEST(MainWindow, AutoEditShowEndsOnTheFinishedEdit)
{
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    w.resize(1400, 900);
    w.setAutoEditShowForTests(400.0);
    QTemporaryDir dir;
    const QString photo = QDir(dir.path()).filePath("beach.png");
    ASSERT_TRUE(beachPicture(640, 360).save(photo));
    AutoEditRequest r;
    r.files = {momentsVideo(), photo};
    r.title = QStringLiteral("Our Trip");
    r.format = 1;
    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(w.autoEdit(r));
    std::cout << "[ info ] show: " << w.lastAutoEditShowSteps() << " steps, " << t.elapsed() << " ms in all" << std::endl;
    EXPECT_GE(w.lastAutoEditShowSteps(), 2 + 1 + 3 + 1) << "2 clip checks, choices, edit steps, done";
    const QVector<Track> shown = w.project()->timeline()->tracks();
    EXPECT_EQ(timelineMediaClips(w.project()), 2);
    EXPECT_TRUE(timelineTexts(w.project()).contains("Our Trip"));
    // The show left exactly the generated edit: undo / redo agree with it.
    w.project()->undoStack()->undo();
    w.project()->undoStack()->redo();
    EXPECT_EQ(w.project()->timeline()->tracks(), shown);
    QFile::remove(w.project()->filePath());
}

