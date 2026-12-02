#pragma once
// Music analysis for beat-synchronised editing.
//
// 1. Onset strength: spectral flux of a log-magnitude spectrogram (mono,
//    12 kHz, 1024-sample frames, ~10.7 ms hop).
// 2. Tempo curve: autocorrelation in 6 s windows and the smoothest path
//    through them (the tempo may drift or jump), weighted towards ~120 BPM
//    against half/double-tempo mistakes.
// 3. Beats: dynamic-programming beat tracking (Ellis 2007) following the
//    local tempo: beats land on strong onsets.
// 4. Bars: beats per bar (2, 3, 4, 6) and where bars start, from the
//    low-frequency accents (kick, bass).
// The grid can be corrected by the user (BeatInfo edit functions).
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
    double bpm = 0;                // typical (median) tempo
    double minBpm = 0, maxBpm = 0; // the tempo's range when it changes
    double confidence = 0;         // 0..1, how clearly periodic the music is
    int beatsPerBar = 4;           // 2, 3, 4 or 6, from the accents
    bool edited = false;           // corrected by the user (kept, never re-detected)
    QVector<Flicks> beats;
    QVector<Flicks> downbeats;     // first beat of each bar
    Flicks duration = 0;

    bool valid() const { return !beats.isEmpty(); }
    Flicks beatInterval() const;           // at the typical tempo
    Flicks beatIntervalAt(Flicks t) const; // the actual beat spacing around t
    bool variableTempo() const;

    // Corrections (they mark the grid as edited).
    void setBeatsPerBar(int n, Flicks barStart = -1); // bars start at the beat nearest barStart
    void shiftTo(Flicks beatTime, Flicks newTime);     // moves all beats so this one lands at newTime
    void addBeat(Flicks t);
    bool removeBeat(Flicks t, Flicks tolerance);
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
    // Saves a corrected grid (used from now on for this file).
    bool store(const MediaItem& item, const BeatInfo& info);
    QString filePathFor(const MediaItem& item) const;

private:
    QString m_dir;
};

} // namespace mf
