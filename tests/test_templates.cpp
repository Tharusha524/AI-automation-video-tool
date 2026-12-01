#include "BeatDetector.h"
#include "Compositor.h"
#include "Layers.h"
#include "MediaImporter.h"
#include "MotionPresets.h"
#include "Project.h"
#include "RenderContext.h"
#include "TemplateEngine.h"
#include "TestMedia.h"

#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QTemporaryDir>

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
