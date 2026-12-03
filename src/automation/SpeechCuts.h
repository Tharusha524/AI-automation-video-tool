#pragma once
// Speech-aware editing: never cut inside a spoken word, prefer the pauses
// between phrases, and turn speech into short caption lines. Pure functions
// (times are source times of one clip), fed by Whisper word timings.

#include "Flicks.h"
#include "Subtitles.h"

#include <QJsonArray>
#include <QString>
#include <QVector>

#include <utility>
#include <vector>

namespace mf {

struct ClipAnalysis;

struct SpokenWord {
    Flicks start = 0;
    Flicks end = 0;
    QString text;
};
using SpeechWords = QVector<SpokenWord>; // sorted by start
using QuietParts = QVector<std::pair<Flicks, Flicks>>; // measured silences (source time)

// From Whisper word-level segments: drops empty pieces and noise tags
// ("[MUSIC]", "(laughs)"), keeps the order.
SpeechWords wordsFromSegments(const QVector<SubtitleSegment>& segments);
// Quiet parts of 16 kHz mono speech audio (at least `minLength`), relative
// to the audio start. Whisper's word timings run into the pauses; these are
// measured from the sound itself.
QVector<std::pair<Flicks, Flicks>> quietParts(const std::vector<float>& samples16k, Flicks minLength = kFlicksPerSecond / 4);
// Sentence and phrase (comma) boundaries moved onto the real pauses in the
// sound - the longer and nearer pause wins, within 0.45 s - and each piece's
// words fitted between them (Whisper's word times drift and often touch).
// Measured on a real interview: Whisper's boundaries fell in a silence 18
// times out of 70, the moved ones 62 times.
void alignWordsToPauses(SpeechWords& words, const QVector<std::pair<Flicks, Flicks>>& quiet);
QJsonArray speechToJson(const SpeechWords& words);
SpeechWords speechFromJson(const QJsonArray& a);

// How bad a cut at time t is: 0 in a pause after a sentence (or before /
// after all speech), a little more in the short gap between two words of one
// sentence, at least 0.5 when it touches a word (Whisper timings are not exact,
// so words get a safety margin), up to 1 in the middle of a word.
double cutPenalty(const SpeechWords& words, Flicks t, Flicks margin = kFlicksPerSecond * 8 / 100);

struct SpeechWindow {
    Flicks start = 0;
    double penalty = 0; // cutPenalty at the start + at the end
};
// Best start for a part of `length` (source time, within [0, avail]) near
// `preferred` (searched within +-range): both ends in pauses first, then as
// much complete speech as possible, then the picture quality (when
// analysed), then close to `preferred`.
SpeechWindow speechAwareStart(const SpeechWords& words, const ClipAnalysis* analysis, Flicks preferred, Flicks length,
                              Flicks avail, Flicks range = 2 * kFlicksPerSecond);

// Caption lines: words grouped into short lines that break at pauses,
// sentence ends and `maxChars`; never overlapping.
QVector<SubtitleSegment> captionLines(const SpeechWords& words, int maxChars = 32,
                                      Flicks pause = kFlicksPerSecond * 35 / 100);

} // namespace mf
