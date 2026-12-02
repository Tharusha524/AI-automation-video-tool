// "Save Timeline as Template": a timeline becomes a reusable template whose
// texts / pictures / colours / music are inputs; everything else is kept.
#include "AppPaths.h"
#include "AppSettings.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "MotionPath.h"
#include "Project.h"
#include "SaveTemplateDialog.h"
#include "TemplateBuilder.h"
#include "TemplateWizard.h"
#include "TestMedia.h"
#include "TimelineCommands.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

QString addMedia(Project& p, const QString& path)
{
    const ImportOutcome o = MediaImporter::importOne(path, nullptr);
    EXPECT_TRUE(o.error.isEmpty()) << o.error.toStdString();
    p.insertMedia(p.mediaCount(), o.item);
    return o.item.id;
}

Clip clipAt(ClipKind kind, Flicks start, Flicks dur)
{
    Clip c;
    c.id = Timeline::newId();
    c.kind = kind;
    c.start = start;
    c.duration = dur;
    return c;
}

// Picture with an effect + path mask; a text (parented to the picture) on a
// curved motion path; a shape; a video with its sound; music.
struct Design {
    QString png, video, music;
    QString pictureId, textId, shapeId, videoId;
    QJsonObject pictureLook;
};

Design buildDesign(Project& p)
{
    const auto& tm = test::media();
    Design d;
    d.png = addMedia(p, tm.png);
    d.video = addMedia(p, tm.video);
    d.music = addMedia(p, tm.mp3);

    Clip pic = clipAt(ClipKind::Media, 0, 3 * S);
    pic.mediaId = d.png;
    pic.props[prop::ScaleX].setKey(0, 100);
    pic.props[prop::ScaleX].setKey(3 * S, 120);
    LayerLook look;
    EffectRef blur;
    blur.uid = "b1";
    blur.type = "blur";
    look.effects = {blur};
    MaskRef m;
    m.uid = "m1";
    m.shape = MaskRef::Shape::Path;
    m.points = {{{-100, -50}, {}, {}}, {{100, -50}, {0, 0}, {20, 30}}, {{0, 80}, {}, {}}};
    look.masks = {m};
    pic.look = look.toJson();
    pic.props[maskPropertyName("m1", "opacity")].value = 100;
    d.pictureLook = pic.look;
    d.pictureId = pic.id;

    Clip vid = clipAt(ClipKind::Media, 3 * S, 2 * S);
    vid.mediaId = d.video;
    vid.linkId = "L1";
    d.videoId = vid.id;
    Clip vidSound = vid;
    vidSound.id = Timeline::newId();

    Clip text = clipAt(ClipKind::Text, S / 2, 2 * S);
    TextStyle ts;
    ts.text = "Hello World";
    ts.fill = 0xFFFF0000;
    text.content = ts.toJson();
    text.parentId = pic.id;
    text.props[prop::PosX].setKey(0, -300);
    text.props[prop::PosX].setKey(2 * S, 300);
    text.props[prop::PosY].setKey(0, 0);
    text.props[prop::PosY].setKey(2 * S, 0);
    setPathHandle(text, 0, true, {0, -150}, true);
    d.textId = text.id;

    Clip shape = clipAt(ClipKind::Shape, S, 2 * S);
    ShapeStyle ss;
    ss.fill = 0xFF00FF00;
    shape.content = ss.toJson();
    d.shapeId = shape.id;

    Clip music = clipAt(ClipKind::Media, 0, 5 * S);
    music.mediaId = d.music;

    QVector<Track> tracks(5);
    for (int i = 0; i < tracks.size(); ++i) {
        tracks[i].id = Timeline::newId();
        tracks[i].type = i < 3 ? TrackType::Video : TrackType::Audio;
    }
    tracks[0].clips = {pic, vid};
    tracks[1].clips = {text};
    tracks[2].clips = {shape};
    tracks[3].clips = {vidSound};
    tracks[4].clips = {music};
    p.undoStack()->push(std::make_unique<ReplaceTracksCommand>(p.timeline(), QStringLiteral("design"), tracks));
    return d;
}

int countKind(const QVector<TemplateInputChoice>& in, TemplateInputChoice::Kind k)
{
    return int(std::count_if(in.begin(), in.end(), [k](const TemplateInputChoice& c) { return c.kind == k; }));
}

const Clip* findClip(const QVector<Track>& tracks, const std::function<bool(const Clip&)>& f, const Track** track = nullptr)
{
    for (const Track& t : tracks)
        for (const Clip& c : t.clips)
            if (f(c)) {
                if (track)
                    *track = &t;
                return &c;
            }
    return nullptr;
}
} // namespace

TEST(TemplateBuilder, TimelineBecomesATemplateWithInputs)
{
    Project p;
    const Design d = buildDesign(p);
    QVector<TemplateInputChoice> inputs = findTemplateInputs(p);
    using K = TemplateInputChoice::Kind;
    EXPECT_EQ(countKind(inputs, K::Picture), 1);
    EXPECT_EQ(countKind(inputs, K::Video), 1);
    EXPECT_EQ(countKind(inputs, K::Text), 1);
    EXPECT_EQ(countKind(inputs, K::Music), 1) << "the video's own sound is not music";
    EXPECT_EQ(countKind(inputs, K::Colour), 2); // red text, green shape

    // Keep the green colour fixed; name the text input.
    for (TemplateInputChoice& in : inputs) {
        if (in.kind == K::Colour && in.current == QLatin1String("#ff00ff00"))
            in.editable = false;
        if (in.kind == K::Text)
            in.label = "Headline";
    }
    TemplateBuildSpec spec;
    spec.name = "Promo Test!";
    spec.description = "Saved from a timeline";
    spec.inputs = inputs;
    QStringList warnings;
    QString error;
    const QJsonObject json = buildTemplate(p, spec, &warnings, &error);
    ASSERT_FALSE(json.isEmpty()) << error.toStdString();
    QTemporaryDir dir;
    const QString path = saveUserTemplate(json, dir.path(), &error);
    ASSERT_FALSE(path.isEmpty()) << error.toStdString();
    EXPECT_TRUE(path.endsWith("user-promo-test.mftemplate.json")) << path.toStdString();

    // Loads like any template.
    TemplateDef tpl;
    for (const TemplateDef& t : loadTemplates(dir.path()))
        if (t.id == QLatin1String("user-promo-test"))
            tpl = t;
    ASSERT_FALSE(tpl.id.isEmpty());
    EXPECT_EQ(tpl.category, QStringLiteral("My Templates"));
    ASSERT_TRUE(tpl.slot("text1"));
    EXPECT_EQ(tpl.slot("text1")->label, QStringLiteral("Headline"));
    EXPECT_EQ(tpl.slot("text1")->defaultValue, QStringLiteral("Hello World"));
    ASSERT_TRUE(tpl.slot("picture1"));
    EXPECT_TRUE(tpl.slot("picture1")->required);
    ASSERT_TRUE(tpl.slot("video1"));
    ASSERT_TRUE(tpl.slot("colour1"));
    EXPECT_FALSE(tpl.slot("colour2")) << "the fixed colour is not an input";
    ASSERT_TRUE(tpl.slot("music"));

    // Same inputs as the original: the timeline comes back the same.
    GeneratorInput same;
    same.media["picture1"] = d.png;
    same.media["video1"] = d.video;
    same.media["music"] = d.music;
    same.beatSync = false;
    GeneratorResult r = generateVideo(tpl, same, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.duration, 5 * S);
    const Clip* text = findClip(r.tracks, [](const Clip& c) { return c.kind == ClipKind::Text; });
    const Clip* origText = p.timeline()->findClip(d.textId);
    ASSERT_TRUE(text);
    EXPECT_EQ(text->content, origText->content);
    EXPECT_EQ(text->props, origText->props) << "keyframes and motion path kept";
    EXPECT_EQ(text->start, S / 2);
    const Clip* pic = findClip(r.tracks, [&](const Clip& c) { return c.mediaId == d.png; });
    ASSERT_TRUE(pic);
    EXPECT_EQ(pic->look, d.pictureLook) << "effects and mask kept";
    EXPECT_EQ(text->parentId, pic->id) << "parent re-linked to the new picture layer";

    // New inputs: other picture, text and colour; the green shape stays.
    GeneratorInput in = same;
    const QString svg = addMedia(p, test::media().svg);
    const QString wav = addMedia(p, test::media().wav);
    in.media["picture1"] = svg;
    in.media["music"] = wav;
    in.texts["text1"] = "Summer Sale";
    in.colours["colour1"] = 0xFF0000FF;
    r = generateVideo(tpl, in, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    text = findClip(r.tracks, [](const Clip& c) { return c.kind == ClipKind::Text; });
    ASSERT_TRUE(text);
    const TextStyle ts = TextStyle::fromJson(text->content);
    EXPECT_EQ(ts.text, QStringLiteral("Summer Sale"));
    EXPECT_EQ(ts.fill, 0xFF0000FFu);
    EXPECT_TRUE(hasMotionPath(*text));
    const Clip* shape = findClip(r.tracks, [](const Clip& c) { return c.kind == ClipKind::Shape; });
    ASSERT_TRUE(shape);
    EXPECT_EQ(ShapeStyle::fromJson(shape->content).fill, 0xFF00FF00u);
    pic = findClip(r.tracks, [&](const Clip& c) { return c.mediaId == svg; });
    ASSERT_TRUE(pic);
    EXPECT_EQ(text->parentId, pic->id);
    // Layer order kept: picture below text below shape.
    int picTrack = -1, textTrack = -1, shapeTrack = -1;
    for (int i = 0; i < r.tracks.size(); ++i)
        for (const Clip& c : r.tracks[i].clips) {
            if (c.id == pic->id) picTrack = i;
            if (c.id == text->id) textTrack = i;
            if (c.id == shape->id) shapeTrack = i;
        }
    EXPECT_LT(picTrack, textTrack);
    EXPECT_LT(textTrack, shapeTrack);
    // The video keeps its sound (linked), the music is the new one.
    const Track* vt = nullptr;
    const Clip* vid = findClip(r.tracks, [&](const Clip& c) { return c.mediaId == d.video; }, &vt);
    ASSERT_TRUE(vid);
    EXPECT_EQ(vid->start, 3 * S);
    EXPECT_FALSE(vid->linkId.isEmpty());
    const Track* at = nullptr;
    const Clip* sound = findClip(r.tracks, [&](const Clip& c) { return c.linkId == vid->linkId && c.id != vid->id; }, &at);
    ASSERT_TRUE(sound);
    EXPECT_EQ(at->type, TrackType::Audio);
    EXPECT_TRUE(findClip(r.tracks, [&](const Clip& c) { return c.mediaId == wav; }));
}

TEST(TemplateBuilder, SaveFromTheAppAndCreateAVideoFromIt)
{
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ProjectSettings ps;
    ps.name = QStringLiteral("Designer");
    ASSERT_TRUE(w.newProject(ps, QDir(dir.path()).filePath(QStringLiteral("Designer.mfproj"))));
    const Design d = buildDesign(*w.project());

    SaveTemplateDialog dlg(findTemplateInputs(*w.project()), w.project()->settings().name);
    dlg.setName("Shop Promo");
    const TemplateBuildSpec spec = dlg.spec();
    EXPECT_EQ(spec.name, QStringLiteral("Shop Promo"));
    const QString path = w.saveTimelineAsTemplate(spec);
    ASSERT_FALSE(path.isEmpty());
    EXPECT_TRUE(path.startsWith(QDir(AppPaths::dataRoot()).filePath("Templates")));

    // The wizard's request: new files for the inputs, new project.
    TemplateDef tpl;
    for (const TemplateDef& t : loadTemplates(QDir(AppPaths::dataRoot()).filePath("Templates")))
        if (t.id == QLatin1String("user-shop-promo"))
            tpl = t;
    ASSERT_FALSE(tpl.id.isEmpty());
    TemplateRequest req;
    req.tpl = tpl;
    req.files["picture1"] = test::media().svg;
    req.files["video1"] = test::media().vertical;
    req.texts["text1"] = "Grand Opening";
    req.newProject = true;
    req.projectName = "From my template";
    req.canvas = QSize(1280, 720); // another size: the design scales
    ASSERT_TRUE(w.createFromTemplate(req));
    const Clip* text = findClip(w.project()->timeline()->tracks(), [](const Clip& c) { return c.kind == ClipKind::Text; });
    ASSERT_TRUE(text);
    EXPECT_EQ(TextStyle::fromJson(text->content).text, QStringLiteral("Grand Opening"));
    EXPECT_NEAR(TextStyle::fromJson(text->content).size, TextStyle().size * 1280.0 / 1920.0, 0.01)
        << "pixel sizes follow the canvas";
    EXPECT_NEAR(text->props.value(prop::PosX).keys.last().value, 300 * 1280.0 / 1920.0, 0.01);
    EXPECT_EQ(w.project()->timeline()->duration(), 5 * S);
}

TEST(TemplateBuilder, ManageSavedTemplates)
{
    QTemporaryDir dir;
    // One saved template.
    Project p;
    const Design d = buildDesign(p);
    TemplateBuildSpec spec;
    spec.name = "Shop Promo";
    spec.inputs = findTemplateInputs(p);
    QString err;
    const QString path = saveUserTemplate(buildTemplate(p, spec, nullptr, &err), dir.path(), &err);
    ASSERT_FALSE(path.isEmpty()) << err.toStdString();
    const QJsonObject before = [&] {
        QFile f(path);
        f.open(QIODevice::ReadOnly);
        return QJsonDocument::fromJson(f.readAll()).object();
    }();

    TemplateManagerDialog dlg(dir.path());
    const int all = dlg.count();
    ASSERT_GT(all, 1) << "your template + the built-in ones";
    dlg.select(0); // yours come first
    dlg.setDetails("Big Sale", "Shops", "For the weekend sale");
    dlg.setSlotLabel(0, "Main picture", "", true);
    ASSERT_TRUE(dlg.saveCurrent(&err)) << err.toStdString();
    TemplateDef t;
    for (const TemplateDef& x : loadTemplates(dir.path()))
        if (x.sourcePath == path)
            t = x;
    EXPECT_EQ(t.name, QStringLiteral("Big Sale"));
    EXPECT_EQ(t.category, QStringLiteral("Shops"));
    EXPECT_EQ(t.description, QStringLiteral("For the weekend sale"));
    EXPECT_EQ(t.inputs[0].label, QStringLiteral("Main picture"));
    EXPECT_EQ(t.json.value("sections"), before.value("sections")) << "the design is untouched";
    EXPECT_EQ(t.id, before.value("id").toString()) << "same template (the wizard still finds it)";

    // A built-in template can't be changed, but copied.
    dlg.select(all - 1);
    EXPECT_FALSE(dlg.saveCurrent(&err));
    const QString copy = dlg.copyCurrent(&err);
    ASSERT_FALSE(copy.isEmpty()) << err.toStdString();
    EXPECT_TRUE(copy.startsWith(dir.path()));
    EXPECT_EQ(dlg.count(), all + 1);
    // The copy is now selected: delete it.
    ASSERT_TRUE(dlg.deleteCurrent(false));
    EXPECT_FALSE(QFileInfo::exists(copy)) << "the copy is deleted";
    EXPECT_TRUE(QFileInfo::exists(path)) << "the other template stays";
    EXPECT_EQ(dlg.count(), all);
}
