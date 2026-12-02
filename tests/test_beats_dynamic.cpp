// Beat tracking when the tempo changes, other metres than 4/4, and grid
// corrections by the user.
#include "AppSettings.h"
#include "BeatDetector.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "PlaybackEngine.h"
#include "Project.h"
#include "TestMedia.h"
#include "TimelineCommands.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>
#include <numbers>
#include <random>

using namespace mf;

namespace {
constexpr int kRate = 12000;
constexpr Flicks S = kFlicksPerSecond;

// Click track: a short bright click on every beat; accented beats (bar
// starts) also get a low "kick" thump.
std::vector<float> clicks(const std::vector<double>& times, const std::vector<bool>& accent, double seconds)
{
    std::vector<float> out(size_t(seconds * kRate), 0.0f);
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> noise(-1.0f, 1.0f);
    for (size_t k = 0; k < times.size(); ++k) {
        const size_t at = size_t(times[k] * kRate);
        for (size_t i = 0; i < size_t(0.03 * kRate) && at + i < out.size(); ++i) {
            const double t = double(i) / kRate;
            out[at + i] += float(0.35 * noise(rng) * std::exp(-t * 120.0));
        }
        if (k < accent.size() && accent[k])
            for (size_t i = 0; i < size_t(0.15 * kRate) && at + i < out.size(); ++i) {
                const double t = double(i) / kRate;
                out[at + i] += float(0.8 * std::sin(2 * std::numbers::pi * 60.0 * t) * std::exp(-t * 25.0));
            }
    }
    return out;
}

// Beat times for a tempo that goes linearly from bpm0 to bpm1.
std::vector<double> rampTimes(double bpm0, double bpm1, double seconds)
{
    std::vector<double> t;
    double x = 0.5;
    while (x < seconds - 0.3) {
        t.push_back(x);
        const double bpm = bpm0 + (bpm1 - bpm0) * x / seconds;
        x += 60.0 / bpm;
    }
    return t;
}

// Share of `truth` beats that have a detected beat within `tol` seconds.
double hitRate(const std::vector<double>& truth, const QVector<Flicks>& found, double tol = 0.05)
{
    int hits = 0;
    for (double t : truth) {
        bool hit = false;
        for (Flicks f : found)
            hit = hit || std::abs(time::toSeconds(f) - t) <= tol;
        hits += hit;
    }
    return truth.empty() ? 0 : double(hits) / double(truth.size());
}

std::vector<bool> everyNth(size_t count, int n)
{
    std::vector<bool> a(count);
    for (size_t i = 0; i < count; ++i)
        a[i] = i % size_t(n) == 0;
    return a;
}
} // namespace

TEST(BeatsDynamic, FollowsATempoRamp)
{
    const std::vector<double> truth = rampTimes(100, 140, 40);
    const BeatInfo b = detectBeatsFromSamples(clicks(truth, everyNth(truth.size(), 4), 40), kRate);
    ASSERT_TRUE(b.valid());
    std::cout << "[ info ] ramp: " << b.minBpm << "-" << b.maxBpm << " BPM, median " << b.bpm << ", "
              << b.beats.size() << " beats (truth " << truth.size() << ")" << std::endl;
    EXPECT_GT(hitRate(truth, b.beats), 0.9);
    EXPECT_LT(double(b.beats.size()), truth.size() * 1.1) << "no extra beats";
    EXPECT_TRUE(b.variableTempo());
    EXPECT_LT(b.minBpm, 110);
    EXPECT_GT(b.maxBpm, 130);
    // The local spacing follows the tempo.
    EXPECT_NEAR(time::toSeconds(b.beatIntervalAt(3 * S)), 60.0 / 103, 0.05);
    EXPECT_NEAR(time::toSeconds(b.beatIntervalAt(37 * S)), 60.0 / 137, 0.05);
}

TEST(BeatsDynamic, FollowsATempoJump)
{
    std::vector<double> truth = rampTimes(90, 90, 20);
    const double last = truth.back();
    for (double x = last + 60.0 / 140; x < 39.7; x += 60.0 / 140)
        truth.push_back(x);
    const BeatInfo b = detectBeatsFromSamples(clicks(truth, everyNth(truth.size(), 4), 40), kRate);
    std::cout << "[ info ] jump: " << b.minBpm << "-" << b.maxBpm << " BPM, " << b.beats.size() << " beats (truth "
              << truth.size() << ")" << std::endl;
    EXPECT_GT(hitRate(truth, b.beats), 0.88);
    EXPECT_NEAR(b.minBpm, 90, 6);
    EXPECT_NEAR(b.maxBpm, 140, 8);
}

TEST(BeatsDynamic, SteadyTempoStaysSteady)
{
    const std::vector<double> truth = rampTimes(120, 120, 30);
    const BeatInfo b = detectBeatsFromSamples(clicks(truth, everyNth(truth.size(), 4), 30), kRate);
    EXPECT_NEAR(b.bpm, 120, 1.5);
    EXPECT_FALSE(b.variableTempo());
    EXPECT_GT(hitRate(truth, b.beats, 0.03), 0.95);
}

TEST(BeatsDynamic, FindsBeatsPerBar)
{
    for (int metre : {3, 4, 2}) {
        const std::vector<double> truth = rampTimes(132, 132, 30);
        const std::vector<bool> acc = everyNth(truth.size(), metre);
        const BeatInfo b = detectBeatsFromSamples(clicks(truth, acc, 30), kRate);
        EXPECT_EQ(b.beatsPerBar, metre) << "metre " << metre;
        // Bars start on the accented beats.
        std::vector<double> bars;
        for (size_t i = 0; i < truth.size(); ++i)
            if (acc[i])
                bars.push_back(truth[i]);
        EXPECT_GT(hitRate(bars, b.downbeats), 0.85) << "metre " << metre;
    }
}

TEST(BeatsDynamic, GridCorrections)
{
    BeatInfo b;
    for (int i = 0; i < 16; ++i)
        b.beats.push_back(Flicks(i) * S / 2);
    b.bpm = 120;
    b.setBeatsPerBar(3, S); // the bar starts at the beat at 1 s
    EXPECT_EQ(b.beatsPerBar, 3);
    EXPECT_TRUE(b.downbeats.contains(S));
    EXPECT_TRUE(b.downbeats.contains(S + 3 * S / 2));
    EXPECT_EQ(b.downbeats.first(), S) << "beats 0 and 0.5 s are the end of an earlier bar";
    EXPECT_TRUE(b.edited);
    b.shiftTo(2 * S + S / 10, 2 * S + S / 5); // nearest beat (2 s) -> 2.2 s, all move by 0.2 s
    EXPECT_EQ(b.beats[4], 2 * S + S / 5);
    EXPECT_EQ(b.beats[0], S / 5);
    b.addBeat(S / 10);
    EXPECT_EQ(b.beats.first(), S / 10);
    EXPECT_TRUE(b.removeBeat(S / 10 + S / 100, S / 20));
    EXPECT_FALSE(b.removeBeat(7 * S + S / 4 + S / 8, S / 50)) << "no beat that close";
    // Saved and loaded with the corrections.
    const BeatInfo back = BeatInfo::fromJson(b.toJson());
    EXPECT_EQ(back.beats, b.beats);
    EXPECT_EQ(back.beatsPerBar, 3);
    EXPECT_TRUE(back.edited);
}

TEST(BeatsDynamic, CorrectTheGridInTheApp)
{
    QTemporaryDir dir;
    // A 3/4 click track as a WAV file.
    const std::vector<double> truth = rampTimes(120, 120, 20);
    const std::vector<float> mono = clicks(truth, everyNth(truth.size(), 3), 20);
    const QString wav = QDir(dir.path()).filePath("waltz.wav");
    {
        QFile f(wav);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        const quint32 data = quint32(mono.size() * 2);
        auto u32 = [&](quint32 v) { f.write(reinterpret_cast<const char*>(&v), 4); };
        auto u16 = [&](quint16 v) { f.write(reinterpret_cast<const char*>(&v), 2); };
        f.write("RIFF");
        u32(36 + data);
        f.write("WAVEfmt ");
        u32(16);
        u16(1);
        u16(1);
        u32(kRate);
        u32(kRate * 2);
        u16(2);
        u16(16);
        f.write("data");
        u32(data);
        for (float v : mono) {
            const qint16 s = qint16(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767));
            f.write(reinterpret_cast<const char*>(&s), 2);
        }
    }
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Beats.mfproj")));
    Project* p = w.project();
    const ImportOutcome o = MediaImporter::importOne(wav, nullptr);
    ASSERT_TRUE(o.error.isEmpty()) << o.error.toStdString();
    p->insertMedia(0, o.item);
    timeline_ops::addMedia(*p, o.item.id, {}, p->timeline()->trackIds(TrackType::Audio)[0], 0, 0);
    w.rebuildRenderContext();
    EXPECT_FALSE(w.editBeatGrid(MainWindow::BeatEdit::AddBeat)) << "no beats detected yet";
    QElapsedTimer t;
    t.start();
    ASSERT_EQ(w.detectBeatsInTimeline(), 1);
    std::cout << "[ perf ] 20 s of music analysed in " << t.elapsed() << " ms" << std::endl;
    const BeatInfo* b = w.beatsFor(*p->findMedia(o.item.id));
    ASSERT_TRUE(b);
    EXPECT_EQ(b->beatsPerBar, 3) << "waltz found";
    // Correct: 4 beats per bar, bars from the playhead's beat.
    w.engine()->seek(time::fromSeconds(truth[5]));
    ASSERT_TRUE(w.editBeatGrid(MainWindow::BeatEdit::BeatsPerBar, 4));
    ASSERT_TRUE(w.editBeatGrid(MainWindow::BeatEdit::BarStartHere));
    b = w.beatsFor(*p->findMedia(o.item.id));
    EXPECT_EQ(b->beatsPerBar, 4);
    EXPECT_TRUE(b->downbeats.contains(b->nearestBeat(time::fromSeconds(truth[5]))));
    // The correction is kept for this music file (a new window reads it from the cache).
    BeatCache cache(AppSettings::global()->folder(Folder::Cache));
    BeatInfo saved;
    ASSERT_TRUE(cache.cached(*p->findMedia(o.item.id), &saved));
    EXPECT_EQ(saved.beatsPerBar, 4);
    EXPECT_TRUE(saved.edited);
    // And can be discarded.
    ASSERT_TRUE(w.editBeatGrid(MainWindow::BeatEdit::DetectAgain));
    EXPECT_EQ(w.beatsFor(*p->findMedia(o.item.id))->beatsPerBar, 3);
}

TEST(BeatsDynamic, Speed)
{
    // 3 minutes of music with a slowly changing tempo.
    const std::vector<double> truth = rampTimes(110, 125, 180);
    const std::vector<float> mono = clicks(truth, everyNth(truth.size(), 4), 180);
    QElapsedTimer t;
    t.start();
    const BeatInfo b = detectBeatsFromSamples(mono, kRate);
    std::cout << "[ perf ] 3 min analysed in " << t.elapsed() << " ms (decoding not included)" << std::endl;
    EXPECT_GT(hitRate(truth, b.beats), 0.9);
    EXPECT_LT(t.elapsed(), 3000);
}
