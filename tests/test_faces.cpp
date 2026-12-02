// Faces (YuNet) and smiles (CLIP), checked against OpenCV's own YuNet code.
#include "AiService.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
const QString kYunet = QStringLiteral("D:/devtools/models/yunet/face_detection_yunet_2023mar.onnx");
const QString kSamples = QStringLiteral("D:/devtools/opencv-4.14.0/opencv/sources/samples/data/");

double iou(const QRectF& a, const QRectF& b)
{
    const QRectF i = a.intersected(b);
    const double ia = i.width() * i.height();
    return ia / (a.width() * a.height() + b.width() * b.height() - ia);
}
} // namespace

TEST(Faces, MatchOpenCvReference)
{
    AiService ai;
    QFile f(QFileInfo(kYunet).dir().filePath("yunet_test.json"));
    if (!ai.supportsClip() || !QFileInfo::exists(kYunet) || !f.open(QIODevice::ReadOnly))
        GTEST_SKIP() << "AI plugin, YuNet model or reference not available";
    const QJsonObject ref = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = ref.begin(); it != ref.end(); ++it) {
        const QImage img(kSamples + it.key());
        ASSERT_FALSE(img.isNull()) << it.key().toStdString();
        QElapsedTimer t;
        t.start();
        QString err;
        const QVector<DetectedFace> faces = ai.detectFaces(kYunet, img, 0.6f, &err);
        std::cout << "[ perf ] " << it.key().toStdString() << ": " << faces.size() << " face(s) in " << t.elapsed()
                  << " ms" << std::endl;
        const QJsonArray want = it.value().toArray();
        ASSERT_EQ(faces.size(), want.size()) << it.key().toStdString() << " " << err.toStdString();
        for (int i = 0; i < want.size(); ++i) {
            const QJsonArray w = want[i].toArray();
            const QRectF box(w[0].toDouble(), w[1].toDouble(), w[2].toDouble(), w[3].toDouble());
            EXPECT_GT(iou(faces[i].box, box), 0.8) << it.key().toStdString();
            // Eyes, nose and mouth within a few pixels.
            for (int k = 0; k < 5; ++k)
                EXPECT_LT(QLineF(faces[i].landmarks[k], QPointF(w[4 + 2 * k].toDouble(), w[5 + 2 * k].toDouble())).length(),
                          std::max(4.0, box.width() * 0.08));
            EXPECT_NEAR(faces[i].score, w[14].toDouble(), 0.08);
        }
    }
    // No faces in a landscape.
    const QImage land(kSamples + "aero3.jpg");
    if (!land.isNull())
        EXPECT_TRUE(ai.detectFaces(kYunet, land).isEmpty());
    // Speed on a full HD frame.
    const QImage hd = QImage(kSamples + "lena.jpg").scaled(1920, 1080);
    ai.detectFaces(kYunet, hd); // warm
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < 5; ++i)
        ai.detectFaces(kYunet, hd);
    std::cout << "[ perf ] 1080p frame: " << t.elapsed() / 5.0 << " ms per detection" << std::endl;
}

// ---------------------------------------------------------------- faces in use
#include "AppSettings.h"
#include "ClipAnalysis.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "Project.h"
#include "SmartClips.h"
#include "TemplateEngine.h"
#include "TestMedia.h"

#include <QTemporaryDir>

namespace {
constexpr Flicks S = kFlicksPerSecond;

ClipAnalysis tenSeconds()
{
    ClipAnalysis a;
    a.valid = true;
    a.duration = 10 * S;
    for (int i = 0; i < 40; ++i) {
        MomentSample m;
        m.time = Flicks(i) * S / 4;
        m.score = 0.7f;
        a.samples << m;
    }
    for (int s = 0; s < 10; ++s) {
        FrameFaces f;
        f.time = Flicks(s) * S + S / 2;
        if (s >= 6 && s <= 8) { // a big smiling face from 6 to 9 s
            f.count = 1;
            f.main = QRectF(0.6, 0.3, 0.25, 0.4);
            f.smile = 0.9f;
        } else if (s == 2) { // a small, serious face at 2 s
            f.count = 1;
            f.main = QRectF(0.1, 0.1, 0.05, 0.08);
            f.smile = 0.1f;
        }
        a.faces << f;
    }
    a.facesDone = true;
    return a;
}
} // namespace

TEST(Faces, PreferPeoplePicksTheSmilingFace)
{
    ClipAnalysis a = tenSeconds();
    EXPECT_EQ(a.bestStart(2 * S), 4 * S) << "without the option: the middle (all moments equal)";
    applyPeople(a);
    const Flicks b = a.bestStart(2 * S);
    EXPECT_GE(b, 6 * S - S / 4);
    EXPECT_LE(b + 2 * S, 9 * S + S / 4) << "start " << time::toSeconds(b);
    EXPECT_GT(peopleScore(a.faces[7]), peopleScore(a.faces[2]) * 3);
    // Saved with the analysis.
    const ClipAnalysis back = ClipAnalysis::fromJson(tenSeconds().toJson());
    ASSERT_EQ(back.faces.size(), 10);
    EXPECT_TRUE(back.facesDone);
    EXPECT_EQ(back.faces[7].main, QRectF(0.6, 0.3, 0.25, 0.4));
}

TEST(Faces, StoryUsesFaces)
{
    QHash<QString, ClipAnalysis> an;
    an["people"] = tenSeconds();
    ClipAnalysis empty;
    empty.valid = true;
    empty.quality = 0.7;
    for (int s = 0; s < 4; ++s) {
        FrameFaces f;
        f.time = Flicks(s) * S;
        empty.faces << f;
    }
    empty.facesDone = true;
    an["place"] = empty;
    an["place2"] = empty;
    // Equal CLIP scores: the faces decide.
    const QVector<double> flat(kStoryRoles, 1.0 / kStoryRoles);
    const StoryPlan p = planStory({"people", "place", "place2"}, an, {{"people", flat}, {"place", flat}, {"place2", flat}}, "Events");
    EXPECT_NE(p.clips.first().id, QStringLiteral("people")) << "a place without faces opens";
    for (const StoryClip& c : p.clips)
        if (c.id == QLatin1String("people"))
            EXPECT_TRUE(c.role == StoryRole::Introduction || c.role == StoryRole::Reaction) << storyRoleName(c.role).toStdString();
}

TEST(Faces, CroppedPicturesKeepTheFaceInView)
{
    // A landscape picture in a vertical (9:16) video, "cover" fit: the sides
    // are cut off, so the face on the right decides what stays visible.
    Project p;
    ProjectSettings ps;
    ps.width = 1080;
    ps.height = 1920;
    p.setSettings(ps);
    const ImportOutcome o = MediaImporter::importOne(test::media().png, nullptr); // 640x360
    ASSERT_TRUE(o.error.isEmpty());
    p.insertMedia(0, o.item);
    const QByteArray json = R"({"format":"MotionForgeTemplate","version":1,"id":"t-cover","name":"Cover",
        "canvas":{"width":1080,"height":1920},
        "slots":[{"id":"clips","type":"media-list","label":"Clips","required":true}],
        "sections":[{"name":"body","repeat":"clips","sceneDuration":2,
                     "layers":[{"kind":"media","layer":0,"media":"{{item}}","fit":"cover"}]}]})";
    const TemplateDef tpl = TemplateDef::fromJson(QJsonDocument::fromJson(json).object(), nullptr);
    GeneratorInput in;
    in.lists["clips"] = {o.item.id};
    in.beatSync = false;
    ClipAnalysis a;
    a.valid = true;
    FrameFaces f;
    f.count = 1;
    f.main = QRectF(0.78, 0.4, 0.08, 0.15); // face near the right edge
    a.faces << f;
    a.facesDone = true;
    in.moments[o.item.id] = a;
    const GeneratorResult r = generateVideo(tpl, in, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    const Clip* c = nullptr;
    for (const Track& t : r.tracks)
        for (const Clip& cl : t.clips)
            if (cl.kind == ClipKind::Media && t.type == TrackType::Video)
                c = &cl;
    ASSERT_TRUE(c);
    // Content fitted into 1080x1920 is 1080x607.5; cover scale = 1920/607.5 = 3.16.
    const double ax = c->props.value(prop::AnchorX).value;
    const double room = (1080 * 1920 / 607.5 - 1080) / 2 / (1920 / 607.5);
    EXPECT_GT(ax, 200) << "moved towards the face";
    EXPECT_LE(ax, room + 0.5) << "never past the picture's edge";
    EXPECT_NEAR(c->props.value(prop::AnchorY).value, 0, 1e-6) << "no room vertically";
    // Without faces: centred.
    in.moments.clear();
    const GeneratorResult r2 = generateVideo(tpl, in, p, nullptr);
    for (const Track& t : r2.tracks)
        for (const Clip& cl : t.clips)
            if (cl.kind == ClipKind::Media && t.type == TrackType::Video)
                EXPECT_EQ(cl.props.value(prop::AnchorX).value, 0.0);
}

TEST(Faces, AnalysisFindsFacesAndSmiles)
{
    const QString lena = kSamples + "lena.jpg", land = kSamples + "aero3.jpg";
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().supportsClip() || !QFileInfo::exists(kYunet) || !QFileInfo::exists(lena))
        GTEST_SKIP() << "AI plugin, face model or sample photos not available";
    const QString before = AppSettings::global()->aiModelPath("yunet"), clipBefore = AppSettings::global()->aiModelPath("clip");
    AppSettings::global()->setAiModelPath("yunet", kYunet);
    AppSettings::global()->setAiModelPath("clip", "D:/devtools/models/clip/vision_model_quantized.onnx");
    QTemporaryDir dir;
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Faces.mfproj")));
    QStringList ids;
    for (const QString& f : {lena, land}) {
        const ImportOutcome o = MediaImporter::importOne(f, nullptr);
        ASSERT_TRUE(o.error.isEmpty());
        w.project()->insertMedia(w.project()->mediaCount(), o.item);
        ids << o.item.id;
    }
    const QHash<QString, ClipAnalysis> an = w.analyseClips(ids, true);
    ASSERT_TRUE(an.value(ids[0]).facesDone);
    ASSERT_EQ(an.value(ids[0]).faces.size(), 1);
    const FrameFaces& f = an.value(ids[0]).faces[0];
    EXPECT_EQ(f.count, 1);
    EXPECT_NEAR(f.main.center().x(), (208 + 146 / 2.0) / 512, 0.05) << "face position (OpenCV reference)";
    EXPECT_GE(f.smile, 0.0f);
    EXPECT_LE(f.smile, 1.0f);
    std::cout << "[ info ] lena smile score " << f.smile << std::endl;
    EXPECT_EQ(an.value(ids[1]).faces.value(0).count, 0) << "no faces in the landscape";
    AppSettings::global()->setAiModelPath("yunet", before);
    AppSettings::global()->setAiModelPath("clip", clipBefore);
}
