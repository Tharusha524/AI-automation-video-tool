#pragma once
// Music analysis for beat-synchronised editing.
//
// 1. Onset strength: spectral flux of a log-magnitude spectrogram (mono,
//    12 kHz, 1024-sample frames, ~10.7 ms hop).
// 2. Tempo: autocorrelation of the onset envelope (60-200 BPM) weighted
//    towards ~120 BPM to avoid half/double-tempo mistakes.
// 3. Beats: dynamic-programming beat tracking (Ellis 2007): beats land on
//    strong onsets while keeping a steady tempo.
// 4. Downbeats: every 4th beat, phase chosen by the strongest accents.
// Runs on a worker thread; a 3-minute song takes well under a second.

#include "MediaItem.h"

#include <QJsonObject>
#include <QObject>

#include <atomic>
#include <complex>
#include <memory>
#include <vector>

namespace mf {

struct BeatInfo {
    double bpm = 0;
    double confidence = 0;     // 0..1, how clearly periodic the music is
    QVector<Flicks> beats;
    QVector<Flicks> downbeats; // first beat of each bar (4/4 assumed)
    Flicks duration = 0;

    bool valid() const { return !beats.isEmpty(); }
    Flicks beatInterval() const;
    // First beat at or after t (or t itself when there are no beats).
    Flicks nextBeat(Flicks t) const;
    // Nearest beat to t.
    Flicks nearestBeat(Flicks t) const;

    QJsonObject toJson() const;
    static BeatInfo fromJson(const QJsonObject& o);
};

// In-place radix-2 FFT (size must be a power of two).
void fft(std::vector<std::complex<float>>& data);

BeatInfo detectBeatsFromSamples(const std::vector<float>& mono, int sampleRate);
BeatInfo detectBeats(const QString& path, const std::atomic<bool>* cancel = nullptr);

// Disk cache (<Cache>/beats) so each song is analysed once.
class BeatCache {
public:
    explicit BeatCache(const QString& cacheDir);
    // Blocking: returns cached analysis or analyses now.
    BeatInfo get(const MediaItem& item, const std::atomic<bool>* cancel = nullptr);
    // Non-blocking: only what is already cached.
    bool cached(const MediaItem& item, BeatInfo* out) const;
    QString filePathFor(const MediaItem& item) const;

private:
    QString m_dir;
};

} // namespace mf
