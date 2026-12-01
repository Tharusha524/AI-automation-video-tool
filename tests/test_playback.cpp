#include "AudioDecoder.h"
#include "AudioMixer.h"
#include "AudioOutput.h"
#include "Compositor.h"
#include "PlaybackEngine.h"
#include "Project.h"
#include "TestMedia.h"
#include "TimelineCommands.h"

#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTest>

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

MediaRef ref(const QString& id, const QString& path, MediaType type)
{
    MediaRef r;
    r.id = id;
    r.path = path;
    r.type = type;
    return r;
}

Clip makeClip(const QString& mediaId, Flicks start, Flicks dur, Flicks in = 0)
{
    Clip c;
    c.id = Timeline::newId();
    c.mediaId = mediaId;
    c.start = start;
    c.duration = dur;
    c.sourceIn = in;
    return c;
}

// V1: numbered video 0..6 s; V2: picture 1..2 s; A1/A2: left-sine wav.
std::shared_ptr<RenderContext> makeContext()
{
    const auto& tm = test::media();
    auto ctx = std::make_shared<RenderContext>();
    ctx->canvas = QSize(320, 180);
    ctx->fps = {25, 1};
    ctx->media.insert("num", ref("num", tm.numbered, MediaType::Video));
    ctx->media.insert("pic", ref("pic", tm.png, MediaType::Image));
    ctx->media.insert("wav", ref("wav", tm.loudWav, MediaType::Audio));
    ctx->timeline.tracks = Timeline::defaultTracks();
    ctx->timeline.tracks[0].clips = {makeClip("num", 0, 6 * S)};
    ctx->timeline.tracks[1].clips = {makeClip("pic", 1 * S, 1 * S)};
    ctx->timeline.tracks[2].clips = {makeClip("wav", 0, 2 * S)};
    ctx->timeline.duration = 6 * S;
    ctx->revision = 1;
    return ctx;
}

QColor centre(const QImage& img) { return img.pixelColor(img.width() / 2, img.height() / 2); }
int frameOf(const QImage& img)
{
    // The 64x64 numbered video is letterboxed in the middle of the frame.
    return test::frameIndexFromColour(img.copy(img.width() / 2 - 8, img.height() / 2 - 8, 16, 16));
}

double rmsLeft(const std::vector<float>& b)
{
    double s = 0;
    for (size_t i = 0; i < b.size() / 2; ++i)
        s += double(b[2 * i]) * b[2 * i];
    return std::sqrt(s / double(b.size() / 2));
}
} // namespace

TEST(Compositor, StacksTracksAndRespectsVisibility)
{
    auto ctx = makeContext();
    Compositor c;
    const QSize out(320, 180);
    EXPECT_EQ(frameOf(c.render(*ctx, time::frameToFlicks(12, ctx->fps), out)), 12);

    // 1.5 s: the picture on V2 covers V1. Its centre is the blue background.
    const QColor pic = centre(c.render(*ctx, S + S / 2, out));
    EXPECT_NEAR(pic.red(), 40, 6);
    EXPECT_NEAR(pic.blue(), 160, 6);

    // Hiding V2 reveals V1 again (frame 37 at 1.5 s).
    ctx->timeline.tracks[1].hidden = true;
    EXPECT_EQ(frameOf(c.render(*ctx, time::frameToFlicks(37, ctx->fps), out)), 37);

    // Gap -> black.
    ctx->timeline.tracks[0].clips[0].duration = S;
    EXPECT_EQ(centre(c.render(*ctx, 3 * S, out)), QColor(Qt::black));

    // Missing media -> red "offline" frame.
    ctx->timeline.tracks[0].clips[0].duration = 6 * S;
    ctx->media["num"].missing = true;
    EXPECT_GT(c.render(*ctx, 3 * S, out).pixelColor(5, 5).red(), 60);
}

TEST(Compositor, SourceInOffsetsTheMedia)
{
    auto ctx = makeContext();
    ctx->timeline.tracks[0].clips = {makeClip("num", 2 * S, 2 * S, time::frameToFlicks(100, {25, 1}))};
    Compositor c;
    // Timeline 2 s + 5 frames shows source frame 105.
    EXPECT_EQ(frameOf(c.render(*ctx, 2 * S + time::frameToFlicks(5, {25, 1}), QSize(320, 180))), 105);
}

TEST(AudioMixer, SumsTracksAndHonoursMute)
{
    auto ctx = makeContext();
    AudioMixer mixer;
    std::vector<float> buf(4800 * 2);
    mixer.mix(*ctx, 12000, 4800, buf.data());
    const double one = rmsLeft(buf);
    EXPECT_NEAR(one, 0.5 / std::sqrt(2.0), 0.02);

    ctx->timeline.tracks[3].clips = {makeClip("wav", 0, 2 * S)};
    mixer.mix(*ctx, 12000, 4800, buf.data());
    EXPECT_NEAR(rmsLeft(buf), 2 * one, 0.03) << "two in-phase copies add up";

    ctx->timeline.tracks[3].muted = true;
    mixer.mix(*ctx, 12000, 4800, buf.data());
    EXPECT_NEAR(rmsLeft(buf), one, 0.02);

    mixer.mix(*ctx, 48000 * 3, 4800, buf.data()); // after the clip
    EXPECT_EQ(rmsLeft(buf), 0.0);
}

TEST(AudioRing, WrapsAroundWithoutLosingSamples)
{
    AudioRing ring(100);
    std::vector<float> in(2 * 70), out(2 * 70);
    for (int round = 0; round < 10; ++round) {
        for (int i = 0; i < 140; ++i)
            in[size_t(i)] = float(round * 1000 + i);
        ASSERT_EQ(ring.write(in.data(), 70), 70);
        ASSERT_EQ(ring.read(out.data(), 70), 70);
        EXPECT_EQ(in, out);
    }
    EXPECT_EQ(ring.write(in.data(), 70), 70);
    EXPECT_EQ(ring.write(in.data(), 70), 30) << "full";
}

TEST(PlaybackEngine, SeekShowsTheExactFrame)
{
    PlaybackEngine::Options opt;
    opt.audio = false;
    PlaybackEngine e(opt);
    e.setPreviewScale(1.0);
    QSignalSpy spy(&e, &PlaybackEngine::frameReady);
    e.setContext(makeContext());
    ASSERT_TRUE(spy.wait(5000));
    spy.clear();
    e.seek(time::frameToFlicks(88, {25, 1}));
    ASSERT_TRUE(spy.wait(5000));
    EXPECT_EQ(frameOf(spy.last().at(0).value<QImage>()), 88);

    // Rapid scrubbing: only the final position matters, intermediate ones are skipped.
    spy.clear();
    for (int f = 0; f < 60; ++f)
        e.seek(time::frameToFlicks(f, {25, 1}));
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 3000 && (spy.isEmpty() || frameOf(spy.last().at(0).value<QImage>()) != 59))
        spy.wait(100);
    ASSERT_FALSE(spy.isEmpty());
    EXPECT_EQ(frameOf(spy.last().at(0).value<QImage>()), 59);
    EXPECT_LT(spy.size(), 60) << "stale seek requests were coalesced";
}

TEST(PlaybackEngine, PlaysInRealTimeWithoutAudio)
{
    PlaybackEngine::Options opt;
    opt.audio = false;
    PlaybackEngine e(opt);
    e.setContext(makeContext());
    QSignalSpy frames(&e, &PlaybackEngine::frameReady);
    QTest::qWait(200);
    frames.clear();
    e.play();
    ASSERT_TRUE(e.isPlaying());
    QTest::qWait(1000);
    e.pause();
    const auto st = e.stats();
    EXPECT_NEAR(time::toSeconds(e.position()), 1.0, 0.15);
    // 25 fps for 1 s: expect nearly every frame, in order.
    EXPECT_GE(st.displayedFrames, 22);
    EXPECT_LE(st.droppedFrames, 2);
    qint64 prev = -1;
    for (int i = 0; i < frames.size() - 1; ++i) { // last one is the paused-frame refresh
        const qint64 t = frames[i].at(1).toLongLong();
        EXPECT_GT(t, prev);
        prev = t;
    }
    std::cout << "[ perf ] playback 25 fps: displayed " << st.displayedFrames << ", dropped " << st.droppedFrames
              << ", avg render " << st.renderMsAvg << " ms\n";
}

TEST(PlaybackEngine, AudioClockDrivesPlayback)
{
    PlaybackEngine::Options opt;
    opt.nullAudioDevice = true; // real-time consumer without a sound card
    PlaybackEngine e(opt);
    e.setContext(makeContext());
    QTest::qWait(100);
    e.play();
    QTest::qWait(800);
    const auto st = e.stats();
    EXPECT_TRUE(st.audioActive);
    const double pos = time::toSeconds(e.position());
    e.pause();
    EXPECT_NEAR(pos, 0.8, 0.2);
    EXPECT_FALSE(e.isPlaying());
}

TEST(PlaybackEngine, StopsAtTheEnd)
{
    PlaybackEngine::Options opt;
    opt.audio = false;
    PlaybackEngine e(opt);
    auto ctx = makeContext();
    for (auto& t : ctx->timeline.tracks)
        for (auto& c : t.clips)
            c.duration = std::min(c.duration, S / 2);
    ctx->timeline.duration = S / 2;
    e.setContext(ctx);
    QSignalSpy playing(&e, &PlaybackEngine::playingChanged);
    e.play();
    ASSERT_EQ(playing.size(), 1); // "started" is emitted synchronously
    ASSERT_TRUE(playing.wait(3000)); // stopped by itself
    EXPECT_FALSE(e.isPlaying());
    EXPECT_FALSE(playing.last().at(0).toBool());
}

TEST(PlaybackEngine, BuildsContextFromProject)
{
    Project p;
    MediaItem m;
    m.id = "num";
    m.path = test::media().numbered;
    m.type = MediaType::Video;
    m.info.duration = 6 * S;
    m.info.hasVideo = true;
    p.insertMedia(0, m);
    timeline_ops::addMedia(p, "num", p.timeline()->trackIds(TrackType::Video)[0], {}, S, 0);
    const RenderContextPtr a = buildRenderContext(p, {}, true);
    const RenderContextPtr b = buildRenderContext(p, {}, true);
    EXPECT_EQ(a->timeline.duration, 7 * S);
    EXPECT_EQ(a->canvas, QSize(1920, 1080));
    EXPECT_TRUE(a->media.contains("num"));
    EXPECT_NE(a->revision, b->revision);
}

TEST(PlaybackEngine, Plays1080p30AtHalfResolutionInRealTime)
{
    // Phase 3 exit criterion: 1080p H.264 plays at >= 25 fps at 1/2 preview.
    auto ctx = std::make_shared<RenderContext>();
    ctx->canvas = QSize(1920, 1080);
    ctx->fps = {30, 1};
    ctx->media.insert("hd", ref("hd", test::media().hd, MediaType::Video));
    ctx->timeline.tracks = Timeline::defaultTracks();
    ctx->timeline.tracks[0].clips = {makeClip("hd", 0, 4 * S)};
    ctx->timeline.duration = 4 * S;
    ctx->revision = 77;

    PlaybackEngine::Options opt;
    opt.audio = false;
    opt.decoderThreads = 2;
    PlaybackEngine e(opt);
    e.setPreviewScale(0.5);
    e.setContext(ctx);
    QTest::qWait(300);
    e.play();
    QTest::qWait(3000);
    e.pause();
    const auto st = e.stats();
    const double fps = st.displayedFrames / 3.0;
    std::cout << "[ perf ] 1080p30 at 1/2 preview: " << fps << " fps shown, " << st.droppedFrames
              << " dropped, avg render " << st.renderMsAvg << " ms/frame\n";
    EXPECT_GE(fps, 25.0);
}

TEST(PlaybackEngine, StartingPlaybackDoesNotBlockTheUi)
{
    PlaybackEngine::Options opt;
    opt.nullAudioDevice = true;
    PlaybackEngine e(opt);
    e.setContext(makeContext());
    QTest::qWait(100);
    QElapsedTimer t;
    t.start();
    e.play();
    const qint64 ms = t.elapsed();
    std::cout << "[ perf ] play() returned after " << ms << " ms\n";
    EXPECT_LT(ms, 60) << "play() must not wait for audio files to open";
    QTest::qWait(600);
    EXPECT_GT(time::toSeconds(e.position()), 0.3) << "audio clock started";
    e.pause();
}
