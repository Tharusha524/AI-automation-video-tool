#pragma once
// Audio measurements for the audio studio:
// - integrated loudness (LUFS, ITU-R BS.1770-4 with gating) and sample peak,
//   used by "Normalize Loudness" (YouTube / Spotify target -14 LUFS);
// - speech (voice activity) ranges, used by "Duck Music Under Voice".
// Everything works on 48 kHz stereo float, as delivered by AudioDecoder.

#include "Flicks.h"

#include <QString>
#include <QVector>

#include <atomic>
#include <cstdint>
#include <utility>

namespace mf {

struct LoudnessResult {
    bool ok = false;      // false: silent / too short / unreadable
    double lufs = -70;    // integrated loudness
    double peakDb = -120; // sample peak (dBFS)
};

// interleaved: 48 kHz stereo.
LoudnessResult measureLoudness(const float* interleaved, std::int64_t frames);
// Measures [start, start + duration) of a file (source time).
LoudnessResult measureFileLoudness(const QString& path, Flicks start, Flicks duration,
                                   const std::atomic<bool>* cancel = nullptr);

// Ranges (source time, within [start, start + duration)) where someone
// speaks (or any clear foreground sound plays above the background).
QVector<std::pair<Flicks, Flicks>> detectSpeech(const QString& path, Flicks start, Flicks duration,
                                                const std::atomic<bool>* cancel = nullptr);
QVector<std::pair<Flicks, Flicks>> detectSpeechInSamples(const float* interleaved, std::int64_t frames);

// Volume change (dB) that brings `measured` to `targetLufs` without the peak
// going above -1 dBFS; clamped to [-30, +20] dB.
double normalizationGainDb(const LoudnessResult& measured, double targetLufs);

} // namespace mf
