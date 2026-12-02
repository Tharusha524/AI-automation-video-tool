// Phase 8 part 1: audio studio (volume, fades, pan, limiter, loudness,
// speech detection, ducking).

#include "AppSettings.h"
#include "AudioAnalysis.h"
#include "AudioGain.h"
#include "AudioMixer.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "Project.h"
#include "RenderContext.h"
#include "TemplateEngine.h"
#include "TestMedia.h"
#include "Theme.h"
#include "TimelineCommands.h"
#include "TimelinePanel.h"
#include "TimelineWidget.h"
#include "UndoStack.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

QString makeAudio(const QString& name, const QString& expr, double seconds)
{
    const QString file = QDir(test::media().dir).filePath(name);
    if (!QFileInfo::exists(file)) {
        QProcess p;
        p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
                {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                 QStringLiteral("aevalsrc='%1':s=48000:d=%2").arg(expr).arg(seconds), "-ac", "2", "-c:a", "pcm_s16le", file});
        p.waitForFinished(60000);
    }
    return file;
}

// Project with one audio clip (a steady 0.5-amplitude 440 Hz tone, 4 s) at 0.
struct ToneProject {
    Project p;
    QString clipId;
    ToneProject()
    {
        const ImportOutcome o = MediaImporter::importOne(makeAudio("tone440.wav", "0.5*sin(2*PI*440*t)", 4), nullptr);
        EXPECT_TRUE(o.error.isEmpty());
        p.insertMedia(0, o.item);
        timeline_ops::addMedia(p, o.item.id, {}, p.timeline()->trackIds(TrackType::Audio)[0], 0, 0);
        for (const Track& t : p.timeline()->tracks())
            for (const Clip& c : t.clips)
                clipId = c.id;
    }
    void set(const QString& name, double v) { timeline_ops::setProperty(p, clipId, name, 0, v, false); }
    std::vector<float> mix(double fromSec, double seconds)
    {
        const RenderContextPtr ctx = buildRenderContext(p, {}, false);
        std::vector<float> out(size_t(2 * seconds * 48000));
        AudioMixer m;
        m.mix(*ctx, std::int64_t(fromSec * 48000), int(seconds * 48000), out.data());
        return out;
    }
};

double rms(const std::vector<float>& v, int channel)
{
    double s = 0;
    for (size_t i = channel; i < v.size(); i += 2)
        s += double(v[i]) * v[i];
    return std::sqrt(s / (v.size() / 2));
}

double peak(const std::vector<float>& v)
{
    double m = 0;
    for (float x : v)
        m = std::max(m, double(std::abs(x)));
    return m;
}
} // namespace

TEST(AudioMixer, VolumePanAndFades)
{
    ToneProject tp;
    ASSERT_FALSE(tp.clipId.isEmpty());
    const double base = rms(tp.mix(1.0, 0.5), 0);
    ASSERT_GT(base, 0.2) << "the tone is audible (exact level depends on FFmpeg's channel mapping)";

    tp.set(prop::Volume, -6.0206);
    EXPECT_NEAR(rms(tp.mix(1.0, 0.5), 0) / base, 0.5, 0.005) << "-6 dB halves the amplitude";
    tp.set(prop::Volume, 0);

    tp.set(prop::Pan, 100);
    const std::vector<float> panned = tp.mix(1.0, 0.5);
    EXPECT_LT(rms(panned, 0), 1e-4) << "full right: left silent";
    EXPECT_NEAR(rms(panned, 1), base, 0.005);
    tp.set(prop::Pan, 0);

    tp.set(prop::FadeIn, 1.0);
    tp.set(prop::FadeOut, 1.0);
    EXPECT_LT(rms(tp.mix(0.0, 0.05), 0), base * 0.01) << "starts silent";
    EXPECT_NEAR(rms(tp.mix(0.49, 0.02), 0) / base, 0.5, 0.03) << "half-way through the S-curve fade";
    EXPECT_NEAR(rms(tp.mix(1.5, 0.5), 0), base, 0.005) << "full volume between the fades";
    EXPECT_LT(rms(tp.mix(3.95, 0.05), 0), base * 0.01) << "ends silent";
}

TEST(AudioMixer, KeyframedVolumeAndLimiter)
{
    ToneProject tp;
    timeline_ops::setAnimated(tp.p, tp.clipId, prop::Volume, 0, true);
    timeline_ops::setProperty(tp.p, tp.clipId, prop::Volume, 0, -30, false);
    timeline_ops::setProperty(tp.p, tp.clipId, prop::Volume, 3 * S, 0, false);
    double last = 0;
    for (double t = 0.2; t < 3.0; t += 0.4) {
        const double r = rms(tp.mix(t, 0.1), 0);
        EXPECT_GT(r, last) << "volume rises along the keyframes at " << t;
        last = r;
    }
    // +12 dB on a 0.5 tone (4x = 2.0 peak) is limited below full scale.
    tp.set(prop::Volume, 0); // (still animated: replace with a static value)
    timeline_ops::setAnimated(tp.p, tp.clipId, prop::Volume, 0, false);
    tp.set(prop::Volume, 12);
    const std::vector<float> loud = tp.mix(1.0, 0.5);
    EXPECT_LE(peak(loud), 1.0);
    EXPECT_GT(peak(loud), 0.95);
    // Below the knee the limiter changes nothing.
    EXPECT_FLOAT_EQ(audio::softLimit(0.5f), 0.5f);
    EXPECT_FLOAT_EQ(audio::softLimit(-0.89f), -0.89f);
    EXPECT_LE(audio::softLimit(5.0f), 1.0f);
    EXPECT_GT(audio::softLimit(0.95f), 0.89f);
    EXPECT_LT(audio::softLimit(0.95f), 0.95f) << "gently compressed above the knee";
}

TEST(AudioAnalysis, LoudnessMatchesTheItuReference)
{
    // A 997 Hz stereo sine at amplitude 0.1 (-20 dBFS) measures -20.0 LUFS.
    const int n = 48000 * 5;
    std::vector<float> s(2 * n);
    for (int i = 0; i < n; ++i)
        s[2 * i] = s[2 * i + 1] = float(0.1 * std::sin(2 * std::numbers::pi * 997.0 * i / 48000.0));
    LoudnessResult r = measureLoudness(s.data(), n);
    ASSERT_TRUE(r.ok);
    EXPECT_NEAR(r.lufs, -20.0, 0.15);
    EXPECT_NEAR(r.peakDb, -20.0, 0.05);
    // Silence is gated out: the same tone followed by 5 s of silence reads the same.
    std::vector<float> withSilence = s;
    withSilence.resize(4 * n, 0.0f);
    EXPECT_NEAR(measureLoudness(withSilence.data(), 2 * n).lufs, -20.0, 0.2);
    std::vector<float> silent(2 * n, 0.0f);
    EXPECT_FALSE(measureLoudness(silent.data(), n).ok);
    // Normalization gain: +6 dB to reach -14, but never above a -1 dBFS peak.
    EXPECT_NEAR(normalizationGainDb(r, -14.0), 6.0, 0.15);
    LoudnessResult loud = r;
    loud.peakDb = -2.0;
    EXPECT_NEAR(normalizationGainDb(loud, -14.0), 1.0, 1e-9);
}

TEST(AudioAnalysis, FindsSpeechPassages)
{
    // Speech-like bursts at 1.0-2.5 s and 4.0-5.0 s over quiet background.
    const int n = 48000 * 6;
    std::vector<float> s(2 * n);
    uint32_t seed = 1;
    for (int i = 0; i < n; ++i) {
        const double t = i / 48000.0;
        seed = seed * 1664525u + 1013904223u;
        const double noise = (double(seed >> 8) / double(1 << 24) - 0.5) * 0.002;
        const bool on = (t >= 1.0 && t < 2.5) || (t >= 4.0 && t < 5.0);
        const double v = noise + (on ? 0.3 * std::sin(2 * std::numbers::pi * 220 * t) * (0.6 + 0.4 * std::sin(2 * std::numbers::pi * 4 * t)) : 0.0);
        s[2 * i] = s[2 * i + 1] = float(v);
    }
    const auto r = detectSpeechInSamples(s.data(), n);
    ASSERT_EQ(r.size(), 2);
    EXPECT_NEAR(time::toSeconds(r[0].first), 1.0, 0.1);
    EXPECT_NEAR(time::toSeconds(r[0].second), 2.5, 0.35); // includes the 250 ms hang-over
    EXPECT_NEAR(time::toSeconds(r[1].first), 4.0, 0.1);
    EXPECT_NEAR(time::toSeconds(r[1].second), 5.0, 0.35);
}

TEST(AudioGain, DuckingWritesVolumeKeyframes)
{
    Clip music;
    music.start = 0;
    music.duration = 10 * S;
    music.props[prop::Volume].value = -3;
    ASSERT_TRUE(audio::duckClip(music, {{2 * S, 4 * S}, {4 * S + S / 2, 5 * S}}, 12, S / 4, S / 2));
    EXPECT_NEAR(music.value(prop::Volume, 3 * S), -15, 1e-6) << "ducked during speech";
    EXPECT_NEAR(music.value(prop::Volume, 4 * S + S / 4), -15, 1e-6) << "short gaps stay ducked (no pumping)";
    EXPECT_NEAR(music.value(prop::Volume, 1 * S), -3, 1e-6) << "normal level before";
    EXPECT_NEAR(music.value(prop::Volume, 7 * S), -3, 1e-6) << "back to normal after";
    const double mid = music.value(prop::Volume, 2 * S - S / 8);
    EXPECT_LT(mid, -3);
    EXPECT_GT(mid, -15) << "ramps down during the attack";
    Clip other = music;
    EXPECT_FALSE(audio::duckClip(other, {{20 * S, 21 * S}}, 12, S / 4, S / 2)) << "speech outside the clip";
}

TEST(MainWindow, NormalizeAndDuckThroughTheApp)
{
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Audio.mfproj")));
    Project* p = w.project();
    // Music: steady tone at 0.05 (quiet). Voice: bursts at 1-2.5 s and 4-5 s.
    const ImportOutcome mo = MediaImporter::importOne(makeAudio("music_quiet.wav", "0.05*sin(2*PI*330*t)", 6), nullptr);
    const ImportOutcome vo = MediaImporter::importOne(
        makeAudio("voice_bursts.wav", "0.3*sin(2*PI*220*t)*(between(t,1,2.5)+between(t,4,5))", 6), nullptr);
    p->insertMedia(0, mo.item);
    p->insertMedia(1, vo.item);
    const QStringList audioTracks = p->timeline()->trackIds(TrackType::Audio);
    ASSERT_GE(audioTracks.size(), 2);
    timeline_ops::addMedia(*p, mo.item.id, {}, audioTracks[0], 0, 0);
    timeline_ops::addMedia(*p, vo.item.id, {}, audioTracks[1], 0, 0);
    const QString musicId = p->timeline()->track(audioTracks[0])->clips[0].id;

    // Normalize the music to -14 LUFS.
    EXPECT_EQ(w.normalizeLoudness({musicId}), 1);
    const double vol = p->timeline()->findClip(musicId)->props.value(prop::Volume).value;
    EXPECT_GT(vol, 5.0) << "quiet music is raised";
    {
        Project solo; // measure the music clip alone with its new volume
        solo.insertMedia(0, mo.item);
        timeline_ops::addMedia(solo, mo.item.id, {}, solo.timeline()->trackIds(TrackType::Audio)[0], 0, 0);
        const QString id = solo.timeline()->track(solo.timeline()->trackIds(TrackType::Audio)[0])->clips[0].id;
        timeline_ops::setProperty(solo, id, prop::Volume, 0, vol, false);
        const RenderContextPtr ctx = buildRenderContext(solo, {}, false);
        std::vector<float> buf(2 * 48000 * 5);
        AudioMixer m;
        m.mix(*ctx, 48000 / 2, 48000 * 5, buf.data());
        EXPECT_NEAR(measureLoudness(buf.data(), 48000 * 5).lufs, -14.0, 0.5);
    }

    // Duck the music under the voice: one undo step.
    const int undoBefore = p->undoStack()->count();
    EXPECT_EQ(w.duckMusicUnderVoice({musicId}), 2);
    EXPECT_EQ(p->undoStack()->count(), undoBefore + 1);
    const Clip* m = p->timeline()->findClip(musicId);
    EXPECT_TRUE(m->props.value(prop::Volume).animated());
    EXPECT_NEAR(m->value(prop::Volume, 2 * S), vol - 12, 0.01);
    EXPECT_NEAR(m->value(prop::Volume, S / 4), vol, 0.01);
    p->undoStack()->undo();
    EXPECT_FALSE(p->timeline()->findClip(musicId)->props.value(prop::Volume).animated());

    // audioClipsOf: a video clip brings its linked audio.
    const ImportOutcome av = MediaImporter::importOne(test::media().video, nullptr);
    p->insertMedia(2, av.item);
    const QStringList added =
        timeline_ops::addMedia(*p, av.item.id, p->timeline()->trackIds(TrackType::Video)[0], audioTracks[0], 10 * S, 0);
    ASSERT_EQ(added.size(), 2);
    QString videoClip;
    for (const QString& id : added) {
        QString tr;
        p->timeline()->findClip(id, &tr);
        if (p->timeline()->track(tr)->type == TrackType::Video)
            videoClip = id;
    }
    const QStringList audioOf = w.audioClipsOf({videoClip});
    ASSERT_EQ(audioOf.size(), 1);
    EXPECT_NE(audioOf.first(), videoClip);
}

TEST(Templates, MusicFadesOutAtTheEnd)
{
    Project p;
    const ImportOutcome photo = MediaImporter::importOne(test::media().png, nullptr);
    const ImportOutcome music = MediaImporter::importOne(makeAudio("tone440.wav", "0.5*sin(2*PI*440*t)", 4), nullptr);
    p.insertMedia(0, photo.item);
    p.insertMedia(1, music.item);
    const QVector<TemplateDef> all = loadTemplates({});
    const TemplateDef* slideshow = nullptr;
    for (const TemplateDef& t : all)
        if (t.id == "event-slideshow")
            slideshow = &t;
    ASSERT_TRUE(slideshow);
    GeneratorInput in;
    in.lists["photos"] = {photo.item.id};
    in.media["music"] = music.item.id;
    const GeneratorResult r = generateVideo(*slideshow, in, p, nullptr);
    ASSERT_TRUE(r.ok);
    bool found = false;
    for (const Track& t : r.tracks)
        for (const Clip& c : t.clips)
            if (c.mediaId == music.item.id) {
                found = true;
                EXPECT_GT(c.props.value(prop::FadeOut).value, 0.5);
            }
    EXPECT_TRUE(found);
}

TEST(Screenshots, AudioStudio)
{
    const QString out = qEnvironmentVariable("MF_SCREENSHOTS");
    if (out.isEmpty())
        GTEST_SKIP() << "set MF_SCREENSHOTS=<folder> to capture screenshots";
    applyDarkTheme(*qApp);
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    w.resize(1600, 940);
    w.show();
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Audio.mfproj")));
    Project* p = w.project();
    const ImportOutcome mo = MediaImporter::importOne(
        makeAudio("music_beat.wav", "0.3*sin(2*PI*110*t)*exp(-6*mod(t,0.5))+0.08*sin(2*PI*660*t)", 12), nullptr);
    const ImportOutcome vo = MediaImporter::importOne(
        makeAudio("voice_long.wav", "0.35*sin(2*PI*180*t)*(0.6+0.4*sin(2*PI*5*t))*(between(t,2,5)+between(t,7,9.5))", 12),
        nullptr);
    p->insertMedia(0, mo.item);
    p->insertMedia(1, vo.item);
    const QStringList audioTracks = p->timeline()->trackIds(TrackType::Audio);
    timeline_ops::addMedia(*p, mo.item.id, {}, audioTracks[0], 0, 0);
    timeline_ops::addMedia(*p, vo.item.id, {}, audioTracks[1], 0, 0);
    const QString musicId = p->timeline()->track(audioTracks[0])->clips[0].id;
    timeline_ops::setProperty(*p, musicId, prop::FadeIn, 0, 1.5, false);
    timeline_ops::setProperty(*p, musicId, prop::FadeOut, 0, 2.0, false);
    w.duckMusicUnderVoice({musicId});
    w.timelinePanel()->timeline()->selectClips({musicId});
    w.timelinePanel()->timeline()->zoomToFit();
    QTest::qWait(500);
    w.grab().save(QDir(out).filePath("audio_studio.png"));
}
