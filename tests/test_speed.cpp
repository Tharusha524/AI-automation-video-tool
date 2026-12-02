#include "AudioDecoder.h"
#include "AudioMixer.h"
#include "Compositor.h"
#include "Project.h"
#include "ProjectStore.h"
#include "TestMedia.h"
#include "TimelineCommands.h"

#include <QDir>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <cmath>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;
constexpr Rational kFps{25, 1};
Flicks fr(int n) { return time::frameToFlicks(n, kFps); }

Clip mediaClip(Flicks start, Flicks dur, Flicks in, double speed = 1.0, bool rev = false)
{
    Clip c;
    c.id = Timeline::newId();
    c.mediaId = "num";
    c.start = start;
    c.duration = dur;
    c.sourceIn = in;
    c.speed = speed;
    c.reversed = rev;
    return c;
}

std::shared_ptr<RenderContext> numberedCtx(const Clip& c)
{
    auto ctx = std::make_shared<RenderContext>();
    ctx->canvas = QSize(64, 64);
    ctx->fps = kFps;
    MediaRef r;
    r.id = "num";
    r.path = test::media().numbered;
    r.type = MediaType::Video;
    r.width = r.height = 64;
    ctx->media.insert("num", r);
    Track t;
    t.id = "v";
    t.type = TrackType::Video;
    t.clips = {c};
    ctx->timeline.tracks = {t};
    ctx->timeline.duration = c.end();
    return ctx;
}

int frameShown(Compositor& comp, const Clip& c, Flicks t)
{
    return test::frameIndexFromColour(comp.render(*numberedCtx(c), t, QSize(64, 64)));
}
} // namespace

TEST(Speed, TimeMappingRoundTrips)
{
    const Clip f = mediaClip(10 * S, 5 * S, 2 * S, 2.0);
    EXPECT_EQ(f.sourceTime(11 * S), 4 * S);
    EXPECT_EQ(f.timelineTime(4 * S), 11 * S);
    EXPECT_EQ(f.sourceSpan(), 10 * S);
    const Clip r = mediaClip(0, 4 * S, 6 * S, 1.5, true);
    EXPECT_EQ(r.sourceTime(2 * S), 3 * S);
    EXPECT_EQ(r.timelineTime(3 * S), 2 * S);
}

TEST(Speed, DoubleSpeedAndReverseShowTheRightFrames)
{
    Compositor comp;
    // 2x: timeline frame k shows source frame 2k.
    const Clip fast = mediaClip(0, fr(75), 0, 2.0);
    for (int k : {0, 10, 37, 74})
        EXPECT_EQ(frameShown(comp, fast, fr(k)), 2 * k) << k;

    // Reversed, whole clip: first frame shows the last source frame.
    Clip rev = mediaClip(0, fr(150), 0);
    QVector<Clip> list{rev};
    edit::setReversed(list, rev.id, true);
    rev = list[0];
    EXPECT_EQ(frameShown(comp, rev, 0), 149);
    EXPECT_EQ(frameShown(comp, rev, fr(49)), 100);
    EXPECT_EQ(frameShown(comp, rev, fr(149)), 0);
}

TEST(Speed, SplitKeepsEveryFrameInPlace)
{
    for (bool reversed : {false, true}) {
        Clip c = mediaClip(0, fr(60), 0, 1.5);
        QVector<Clip> list{c};
        if (reversed)
            edit::setReversed(list, c.id, true);
        c = list[0];
        edit::ClipLists lists;
        lists["v"] = {c};
        edit::split(lists, {c.id}, fr(23));
        ASSERT_EQ(lists["v"].size(), 2);
        // Source time at every frame is unchanged by the split.
        for (int k = 0; k < 60; ++k) {
            const Flicks t = fr(k);
            const Clip& piece = t < fr(23) ? lists["v"][0] : lists["v"][1];
            EXPECT_EQ(piece.sourceTime(t), c.sourceTime(t)) << (reversed ? "reversed " : "forward ") << k;
        }
    }
}

TEST(Speed, SetSpeedKeepsContentAndRespectsNextClip)
{
    QVector<Clip> list{mediaClip(0, 4 * S, 0), mediaClip(10 * S, S, 0)};
    edit::setSpeed(list, list[0].id, 2.0, fr(1));
    EXPECT_EQ(list[0].duration, 2 * S);
    EXPECT_EQ(list[0].sourceSpan(), 4 * S) << "same content, played faster";
    edit::setSpeed(list, list[0].id, 0.25, fr(1)); // would be 16 s long
    EXPECT_EQ(list[0].end(), 10 * S) << "stops at the next clip";
}

TEST(Speed, TrimLimitsFollowSpeedAndDirection)
{
    const Flicks media = 6 * S;
    QVector<Clip> fwd{mediaClip(0, S, 0, 2.0)};
    EXPECT_EQ(edit::trim(fwd, fwd[0].id, edit::Edge::End, 100 * S, media, fr(1), false), 3 * S)
        << "6 s of media at 2x lasts 3 s";
    Clip r = mediaClip(5 * S, S, 0);
    QVector<Clip> rev{r};
    edit::setReversed(rev, r.id, true); // shows source 1 s .. 0 s
    EXPECT_EQ(edit::trim(rev, rev[0].id, edit::Edge::End, 100 * S, media, fr(1), false), 6 * S)
        << "reversed: nothing before source 0";
    EXPECT_EQ(edit::trim(rev, rev[0].id, edit::Edge::Start, 0, media, fr(1), false), 0)
        << "reversed: start can reveal up to the media end";
    EXPECT_EQ(rev[0].sourceIn, 6 * S);
}

TEST(Speed, AudioPitchFollowsSpeed)
{
    auto ctx = std::make_shared<RenderContext>();
    MediaRef a;
    a.id = "wav";
    a.path = test::media().loudWav; // 440 Hz on the left channel
    a.type = MediaType::Audio;
    ctx->media.insert("wav", a);
    Track t;
    t.id = "a";
    t.type = TrackType::Audio;
    Clip c;
    c.id = "c";
    c.mediaId = "wav";
    c.duration = S;
    c.speed = 2.0;
    c.props[prop::KeepPitch].value = 0; // tape style
    t.clips = {c};
    ctx->timeline.tracks = {t};
    AudioMixer mixer;
    std::vector<float> buf(4800 * 2);
    mixer.mix(*ctx, 4800, 4800, buf.data()); // 0.1 s
    int crossings = 0;
    for (int i = 1; i < 4800; ++i)
        crossings += (buf[2 * (i - 1)] < 0) != (buf[2 * i] < 0);
    EXPECT_NEAR(crossings / 2.0 / 0.1, 880.0, 30.0) << "tape style: 2x speed doubles the pitch";
    // Default: the pitch is kept.
    ctx->timeline.tracks[0].clips[0].props.remove(prop::KeepPitch);
    AudioMixer keep;
    keep.mix(*ctx, 4800, 4800, buf.data());
    crossings = 0;
    for (int i = 1; i < 4800; ++i)
        crossings += (buf[2 * (i - 1)] < 0) != (buf[2 * i] < 0);
    EXPECT_NEAR(crossings / 2.0 / 0.1, 440.0, 30.0) << "2x speed keeps the pitch";

    ctx->timeline.tracks[0].clips[0].speed = 1.0;
    ctx->timeline.tracks[0].clips[0].reversed = true;
    ctx->timeline.tracks[0].clips[0].sourceIn = S;
    mixer.mix(*ctx, 4800, 4800, buf.data());
    double rms = 0;
    for (int i = 0; i < 4800; ++i)
        rms += double(buf[2 * i]) * buf[2 * i];
    EXPECT_NEAR(std::sqrt(rms / 4800), 0.5 / std::sqrt(2.0), 0.03) << "reversed audio is still the tone";
}

TEST(Speed, OpsLinkedPairAndFormat4)
{
    QTemporaryDir dir;
    Project p;
    MediaItem m;
    m.id = "vid";
    m.path = test::media().video;
    m.type = MediaType::Video;
    m.info.duration = 2 * S;
    m.info.hasVideo = m.info.hasAudio = true;
    p.insertMedia(0, m);
    const QString v1 = p.timeline()->trackIds(TrackType::Video)[0];
    const QString a1 = p.timeline()->trackIds(TrackType::Audio)[0];
    const QStringList ids = timeline_ops::addMedia(p, "vid", v1, a1, 0, 0);
    ASSERT_TRUE(timeline_ops::setSpeed(p, ids[0], 2.0));
    EXPECT_EQ(p.timeline()->findClip(ids[0])->duration, S);
    EXPECT_EQ(p.timeline()->findClip(ids[1])->duration, S) << "linked audio follows";
    ASSERT_TRUE(timeline_ops::setReversed(p, ids[0], true));
    EXPECT_TRUE(p.timeline()->findClip(ids[1])->reversed);
    timeline_ops::updateLook(p, ids[0], [](QJsonObject& o) { o["blend"] = 3; }, "Blend");

    const QString file = QDir(dir.path()).filePath("speed.mfproj");
    ASSERT_TRUE(ProjectStore::save(p, file, {}, nullptr));
    Project q;
    ASSERT_TRUE(ProjectStore::load(q, file).ok);
    const Clip* c = q.timeline()->findClip(ids[0]);
    ASSERT_TRUE(c);
    EXPECT_DOUBLE_EQ(c->speed, 2.0);
    EXPECT_TRUE(c->reversed);
    EXPECT_EQ(c->look.value("blend").toInt(), 3);
}
