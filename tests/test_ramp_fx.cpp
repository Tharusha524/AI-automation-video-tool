// Speed ramps (time remap) and audio effects (EQ, low cut, compressor).

#include "AudioMixer.h"
#include "Compositor.h"
#include "MediaImporter.h"
#include "Project.h"
#include "ProjectStore.h"
#include "RenderContext.h"
#include "SpeedRamp.h"
#include "TestMedia.h"
#include "TimelineCommands.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>

#include <QElapsedTimer>

#include <gtest/gtest.h>

#include <iostream>

#include <cmath>
#include <numbers>
#include <vector>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

Clip rampClip(const QString& preset, double slow = 0.25, double fast = 3.0, Flicks mediaLen = 60 * S)
{
    Clip c;
    c.id = "c";
    c.mediaId = "m";
    c.start = 2 * S;
    c.duration = 4 * S;
    c.sourceIn = 5 * S;
    EXPECT_TRUE(applySpeedRamp(c, preset, slow, fast, mediaLen));
    return c;
}

QString toneFile(const QString& name, const QString& expr, double seconds)
{
    const QString f = QDir(test::media().dir).filePath(name);
    if (!QFileInfo::exists(f)) {
        QProcess p;
        p.start(QStringLiteral(MF_TEST_FFMPEG_EXE), {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                                                     QStringLiteral("aevalsrc='%1':s=48000:d=%2").arg(expr).arg(seconds),
                                                     "-ac", "2", "-c:a", "pcm_s16le", f});
        p.waitForFinished(60000);
    }
    return f;
}

// Project with one audio clip; returns the clip id.
QString audioProject(Project& p, const QString& file)
{
    const ImportOutcome o = MediaImporter::importOne(file, nullptr);
    EXPECT_TRUE(o.error.isEmpty());
    p.insertMedia(0, o.item);
    timeline_ops::addMedia(p, o.item.id, {}, p.timeline()->trackIds(TrackType::Audio)[0], 0, 0);
    return p.timeline()->track(p.timeline()->trackIds(TrackType::Audio)[0])->clips[0].id;
}

std::vector<float> mixOf(const Project& p, double fromSec, double seconds, AudioMixer* mixer = nullptr)
{
    const RenderContextPtr ctx = buildRenderContext(p, {}, false);
    std::vector<float> out(size_t(2 * seconds * 48000));
    AudioMixer local;
    (mixer ? *mixer : local).mix(*ctx, std::int64_t(fromSec * 48000), int(seconds * 48000), out.data());
    return out;
}

double rms(const std::vector<float>& v)
{
    double s = 0;
    for (size_t i = 0; i < v.size(); i += 2)
        s += double(v[i]) * v[i];
    return std::sqrt(s / double(v.size() / 2));
}

double zeroCrossingHz(const std::vector<float>& v)
{
    int z = 0;
    for (size_t i = 2; i < v.size(); i += 2)
        z += (v[i - 2] < 0) != (v[i] < 0);
    return z / 2.0 / (double(v.size() / 2) / 48000.0);
}
} // namespace

TEST(SpeedRamp, SmoothSlowMotionCurve)
{
    const Clip c = rampClip("slowmo-middle", 0.25);
    ASSERT_TRUE(c.hasSpeedRamp());
    EXPECT_EQ(c.sourceTime(c.start), 5 * S) << "starts where the clip started";
    EXPECT_NEAR(c.speedAt(c.start + S / 4), 1.0, 0.05);
    EXPECT_NEAR(c.speedAt(c.start + 2 * S), 0.25, 0.03) << "slow motion in the middle";
    EXPECT_NEAR(c.speedAt(c.end() - S / 4), 1.0, 0.05);
    EXPECT_EQ(c.duration, 4 * S) << "ramps keep the clip length";
    EXPECT_LT(c.sourceSpan(), 4 * S) << "uses less footage than normal speed";
    // Monotonic, and the inverse maps back (within 1 ms).
    Flicks prev = -1;
    for (int i = 0; i <= 40; ++i) {
        const Flicks t = c.start + c.duration * i / 40;
        const Flicks st = c.sourceTime(t);
        EXPECT_GE(st, prev);
        prev = st;
        EXPECT_NEAR(time::toSeconds(c.timelineTime(st)), time::toSeconds(t), 0.001) << i;
    }
}

TEST(SpeedRamp, FreezeFitAndRemove)
{
    const Clip f = rampClip("freeze-middle");
    EXPECT_NEAR(time::toSeconds(f.sourceTime(f.start + 21 * S / 10)), time::toSeconds(f.sourceTime(f.start + 23 * S / 10)), 0.005)
        << "frozen frame in the middle";
    // Speed-up 5x for 4 s needs ~11 s of footage but only 3 s are left: the curve is scaled to fit.
    const Clip fit = rampClip("speed-up", 0.25, 5.0, 8 * S);
    EXPECT_LE(fit.sourceTime(fit.end()), 8 * S + S / 100);
    EXPECT_GT(fit.speedAt(fit.end() - S / 4), fit.speedAt(fit.start + S / 4)) << "still accelerates";
    Clip off = rampClip("hero");
    ASSERT_TRUE(applySpeedRamp(off, "none", 0.3, 2, 60 * S));
    EXPECT_FALSE(off.hasSpeedRamp());
    EXPECT_EQ(off.sourceIn, 5 * S);
    EXPECT_EQ(off.sourceTime(off.start + S), 6 * S) << "back to normal speed";
    Clip bad;
    EXPECT_FALSE(applySpeedRamp(bad, "no-such-ramp", 0.5, 2, 0));
}

TEST(SpeedRamp, SplitAndTrimKeepTheContent)
{
    const Clip c = rampClip("hero", 0.3, 2.5);
    QVector<Clip> clips{c};
    edit::ClipLists lists{{"t", clips}};
    edit::split(lists, {"c"}, c.start + 17 * S / 10);
    ASSERT_EQ(lists["t"].size(), 2);
    for (int i = 0; i < 40; ++i) {
        const Flicks t = c.start + c.duration * i / 40;
        const Clip& piece = t < lists["t"][1].start ? lists["t"][0] : lists["t"][1];
        EXPECT_NEAR(time::toSeconds(piece.sourceTime(t)), time::toSeconds(c.sourceTime(t)), 1e-6) << "at " << i;
    }
    QVector<Clip> one{c};
    edit::trim(one, "c", edit::Edge::Start, c.start + S, 60 * S, 1, false);
    for (int i = 0; i < 30; ++i) {
        const Flicks t = one[0].start + one[0].duration * i / 30;
        EXPECT_NEAR(time::toSeconds(one[0].sourceTime(t)), time::toSeconds(c.sourceTime(t)), 1e-6);
    }
}

TEST(SpeedRamp, VideoShowsTheRightFramesAndSaves)
{
    // numbered.mp4: frame N has colour (N%16*16+8, N/16*16+8, 0), 25 fps.
    Project p;
    const ImportOutcome o = MediaImporter::importOne(test::media().numbered, nullptr);
    ASSERT_TRUE(o.error.isEmpty());
    p.insertMedia(0, o.item);
    timeline_ops::addMedia(p, o.item.id, p.timeline()->trackIds(TrackType::Video)[0], {}, 0, 0);
    const QString id = p.timeline()->track(p.timeline()->trackIds(TrackType::Video)[0])->clips[0].id;
    timeline_ops::trimClip(p, id, edit::Edge::End, 4 * S, false);
    timeline_ops::updateClip(p, id, [&](Clip& c) { applySpeedRamp(c, "slowmo-middle", 0.25, 2, o.item.info.duration); }, "ramp");
    const Clip c = *p.timeline()->findClip(id);
    const RenderContextPtr ctx = buildRenderContext(p, {}, false);
    Compositor comp;
    for (double sec : {0.4, 1.6, 2.0, 2.4, 3.6}) {
        const Flicks t = Flicks(sec * S);
        const int expect = int(time::toSeconds(c.mediaTime(t)) * 25 + 1e-6);
        const QImage img = comp.render(*ctx, t, {320, 180});
        const QColor px = img.pixelColor(160, 90);
        const int frame = (px.green() / 16) * 16 + px.red() / 16;
        EXPECT_NEAR(frame, expect, 1) << "at " << sec << " s";
    }
    QTemporaryDir dir;
    QString err;
    ASSERT_TRUE(ProjectStore::save(p, dir.filePath("r.mfproj"), SaveOptions{}, &err)) << err.toStdString();
    Project q;
    ASSERT_TRUE(ProjectStore::load(q, dir.filePath("r.mfproj")).ok);
    const Clip* back = q.timeline()->findClip(id);
    ASSERT_TRUE(back);
    EXPECT_TRUE(back->hasSpeedRamp());
    EXPECT_EQ(back->sourceTime(2 * S), c.sourceTime(2 * S));
}

TEST(SpeedRamp, AudioFollowsTheRamp)
{
    Project p;
    const QString id = audioProject(p, toneFile("tone_long.wav", "0.5*sin(2*PI*440*t)", 30));
    timeline_ops::trimClip(p, id, edit::Edge::End, 6 * S, false);
    timeline_ops::updateClip(p, id, [&](Clip& c) { applySpeedRamp(c, "slowmo-middle", 0.5, 2, 30 * S); }, "ramp");
    EXPECT_NEAR(zeroCrossingHz(mixOf(p, 0.2, 0.6)), 440, 15) << "normal speed: normal pitch";
    EXPECT_NEAR(zeroCrossingHz(mixOf(p, 2.7, 0.6)), 440, 15) << "half speed: pitch kept (default)";
    timeline_ops::updateClip(p, id, [&](Clip& c) { c.props[prop::KeepPitch].value = 0; }, "tape");
    EXPECT_NEAR(zeroCrossingHz(mixOf(p, 2.7, 0.6)), 220, 12) << "half speed: an octave lower (tape style)";
}

namespace {
// Time (s) of the loudest 10 ms in the first channel.
double loudestAt(const std::vector<float>& v, double fromSec)
{
    const size_t win = 480;
    double best = -1;
    size_t at = 0;
    for (size_t a = 0; a + win < v.size() / 2; a += win / 2) {
        double e = 0;
        for (size_t i = a; i < a + win; ++i)
            e += double(v[2 * i]) * v[2 * i];
        if (e > best) {
            best = e;
            at = a;
        }
    }
    return fromSec + double(at + win / 2) / 48000.0;
}
} // namespace

TEST(KeepPitch, BeepLandsOnTimeAndPlaybackIsSmooth)
{
    // A short 1 kHz beep at 1.0 s in the source, silence elsewhere.
    Project p;
    const QString id = audioProject(p, toneFile("beep_at_1s.wav", "if(between(t,1,1.1),0.5*sin(2*PI*1000*t),0)", 4));
    timeline_ops::setSpeed(p, id, 0.5); // half speed: the beep at 2.0 s, still 1 kHz
    const std::vector<float> mix = mixOf(p, 0.0, 4.0);
    EXPECT_NEAR(loudestAt(mix, 0.0), 2.1, 0.08) << "beep (1.0-1.1 s source) is at 2.0-2.2 s";
    std::vector<float> beep(mix.begin() + 2 * 48000 * 2 + 2 * 4800, mix.begin() + 2 * 48000 * 2 + 2 * 14400);
    EXPECT_NEAR(zeroCrossingHz(beep), 1000, 40) << "pitch kept";
    // Starting in the middle (a seek) gives the same sound as playing through.
    const std::vector<float> fromMid = mixOf(p, 1.9, 0.4);
    EXPECT_NEAR(loudestAt(fromMid, 1.9), 2.1, 0.08);
    // Small blocks (like real-time playback) don't click: no sample jumps.
    AudioMixer mixer;
    const RenderContextPtr ctx = buildRenderContext(p, {}, false);
    std::vector<float> all(2 * 48000 * 3), block(2 * 512);
    for (int pos = 0; pos + 512 <= 48000 * 3; pos += 512) {
        mixer.mix(*ctx, pos, 512, block.data());
        std::copy(block.begin(), block.end(), all.begin() + 2 * pos);
    }
    double maxJump = 0;
    for (size_t i = 2 * (2 * 48000); i < 2 * (2 * 48000 + 9600); i += 2)
        maxJump = std::max(maxJump, double(std::abs(all[i] - all[i - 2])));
    EXPECT_LT(maxJump, 0.25) << "smooth (a 1 kHz sine of 0.5 changes at most ~0.07 per sample)";
    EXPECT_NEAR(loudestAt(all, 0.0), 2.1, 0.08) << "block by block: same timing";
}

TEST(AudioEffects, EqualizerLowCutAndCompressor)
{
    Project p;
    const QString low = audioProject(p, toneFile("tone60.wav", "0.1*sin(2*PI*60*t)", 3));
    auto setProp = [&](const QString& id, const QString& name, double v) {
        timeline_ops::setProperty(p, id, name, 0, v, false);
    };
    const double dry = rms(mixOf(p, 1.0, 1.0));
    setProp(low, prop::EqLow, 12);
    EXPECT_NEAR(20 * std::log10(rms(mixOf(p, 1.0, 1.0)) / dry), 12.0, 1.0) << "bass +12 dB at 60 Hz";
    setProp(low, prop::EqLow, 0);
    setProp(low, prop::LowCut, 200);
    EXPECT_LT(20 * std::log10(rms(mixOf(p, 1.0, 1.0)) / dry), -15.0) << "low cut removes 60 Hz rumble";

    Project hp;
    const QString high = audioProject(hp, toneFile("tone15k.wav", "0.1*sin(2*PI*15000*t)", 3));
    const double dryHigh = rms(mixOf(hp, 1.0, 1.0));
    timeline_ops::setProperty(hp, high, prop::EqLow, 0, 12, false);
    EXPECT_NEAR(20 * std::log10(rms(mixOf(hp, 1.0, 1.0)) / dryHigh), 0.0, 0.5) << "bass does not touch 15 kHz";
    timeline_ops::setProperty(hp, high, prop::EqHigh, 0, -9, false);
    EXPECT_NEAR(20 * std::log10(rms(mixOf(hp, 1.0, 1.0)) / dryHigh), -9.0, 1.0) << "treble -9 dB (full shelf above 6 kHz)";

    // Compressor: loud (0.8) and quiet (0.1) halves end up closer together.
    Project cp;
    const QString dyn = audioProject(cp, toneFile("dynamics.wav", "(0.1+0.7*gte(mod(t,2),1))*sin(2*PI*300*t)", 4));
    auto spread = [&] { return rms(mixOf(cp, 1.3, 0.5)) / rms(mixOf(cp, 0.3, 0.5)); };
    const double before = spread();
    timeline_ops::setProperty(cp, dyn, prop::Compressor, 0, 100, false);
    const double after = spread();
    EXPECT_NEAR(before, 8.0, 0.3);
    EXPECT_LT(after, before / 2.5) << "dynamic range reduced: " << before << " -> " << after;
}

TEST(AudioEffects, ContinuousAcrossBlocks)
{
    Project p;
    const QString id = audioProject(p, toneFile("tone60.wav", "0.1*sin(2*PI*60*t)", 3));
    timeline_ops::setProperty(p, id, prop::EqLow, 0, 9, false);
    timeline_ops::setProperty(p, id, prop::Compressor, 0, 60, false);
    const std::vector<float> whole = mixOf(p, 0.5, 1.0);
    AudioMixer m; // the same mixer for consecutive blocks, like playback
    std::vector<float> parts;
    for (int k = 0; k < 10; ++k) {
        const std::vector<float> b = mixOf(p, 0.5 + k * 0.1, 0.1, &m);
        parts.insert(parts.end(), b.begin(), b.end());
    }
    ASSERT_EQ(parts.size(), whole.size());
    double maxDiff = 0;
    for (size_t i = 0; i < whole.size(); ++i)
        maxDiff = std::max(maxDiff, double(std::abs(whole[i] - parts[i])));
    EXPECT_LT(maxDiff, 1e-4) << "filters keep their state between blocks (no clicks)";
}

TEST(KeepPitch, CostIsSmall)
{
    Project p;
    const QString id = audioProject(p, toneFile("tone_long.wav", "0.5*sin(2*PI*440*t)", 30));
    timeline_ops::setSpeed(p, id, 0.8);
    AudioMixer mixer;
    const RenderContextPtr ctx = buildRenderContext(p, {}, false);
    std::vector<float> block(2 * 1024);
    QElapsedTimer t;
    t.start();
    for (int pos = 0; pos + 1024 <= 48000 * 20; pos += 1024)
        mixer.mix(*ctx, pos, 1024, block.data());
    const double ms = double(t.elapsed());
    std::cout << "[ perf ] 20 s of time-stretched stereo audio mixed in " << ms << " ms (" << ms / 200.0
              << " % of real time)" << std::endl;
    EXPECT_LT(ms, 4000) << "well under real time";
}

TEST(TrackSound, VolumePanEqAndSaving)
{
    Project p;
    const QString id = audioProject(p, toneFile("tone440_3s.wav", "0.3*sin(2*PI*440*t)", 3));
    QString trackId;
    ASSERT_TRUE(p.timeline()->findClip(id, &trackId));
    const double dry = rms(mixOf(p, 1.0, 0.5));
    auto setMix = [&](auto fn) {
        QVector<Track> tracks = p.timeline()->tracks();
        for (Track& t : tracks)
            if (t.id == trackId)
                fn(t);
        p.undoStack()->push(std::make_unique<ReplaceTracksCommand>(p.timeline(), "mix", tracks));
    };
    setMix([](Track& t) { t.volumeDb = -6; });
    EXPECT_NEAR(rms(mixOf(p, 1.0, 0.5)) / dry, 0.501, 0.02) << "-6 dB = half";
    // Pan fully left: the right channel goes quiet.
    setMix([](Track& t) { t.volumeDb = 0; t.pan = -100; });
    const std::vector<float> m = mixOf(p, 1.0, 0.5);
    double right = 0;
    for (size_t i = 1; i < m.size(); i += 2)
        right += double(m[i]) * m[i];
    EXPECT_LT(std::sqrt(right / (m.size() / 2)), dry * 0.05);
    // Track EQ: treble cut barely touches 440 Hz, bass cut does.
    setMix([](Track& t) { t.pan = 0; t.eqHigh = -12; });
    EXPECT_NEAR(rms(mixOf(p, 1.0, 0.5)) / dry, 1.0, 0.1);
    setMix([](Track& t) { t.eqHigh = 0; t.eqLow = -12; t.eqMid = -6; });
    EXPECT_LT(rms(mixOf(p, 1.0, 0.5)) / dry, 0.97) << "440 Hz: a little quieter";
    {
        // A bass tone: the -12 dB bass shelf clearly lowers it.
        Project b;
        const QString bid = audioProject(b, toneFile("tone100_3s.wav", "0.3*sin(2*PI*100*t)", 3));
        QString btrack;
        ASSERT_TRUE(b.timeline()->findClip(bid, &btrack));
        const double bassDry = rms(mixOf(b, 1.0, 0.5));
        QVector<Track> tracks = b.timeline()->tracks();
        for (Track& t : tracks)
            if (t.id == btrack)
                t.eqLow = -12;
        b.undoStack()->push(std::make_unique<ReplaceTracksCommand>(b.timeline(), "bass", tracks));
        EXPECT_LT(rms(mixOf(b, 1.0, 0.5)) / bassDry, 0.45) << "bass cut by about 9-12 dB";
    }
    // Saved and loaded.
    QTemporaryDir dir;
    QString err;
    ASSERT_TRUE(ProjectStore::save(p, dir.filePath("mix.mfproj"), SaveOptions{}, &err)) << err.toStdString();
    Project q;
    ASSERT_TRUE(ProjectStore::load(q, dir.filePath("mix.mfproj")).ok);
    const Track* t = q.timeline()->track(trackId);
    ASSERT_TRUE(t);
    EXPECT_EQ(t->eqLow, -12);
    EXPECT_EQ(t->eqMid, -6);
    EXPECT_TRUE(t->hasMix());
    // Undo puts the plain track back.
    while (p.timeline()->track(trackId)->hasMix())
        p.undoStack()->undo();
    EXPECT_NEAR(rms(mixOf(p, 1.0, 0.5)) / dry, 1.0, 0.01);
}
