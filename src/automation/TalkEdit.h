#pragma once
// Talking videos (interviews, vlogs, talks): the edit follows the sentences.
// The talk is split into sentences (from Whisper), filler ("Okay.", "Um.")
// and repeats ("I'm good. I'm good.") are left out, the best sentences are
// kept for the wanted length - in their original order, cut only in the
// pauses - and the timeline is built from them. Pure functions.

#include "ClipAnalysis.h"
#include "SpeechCuts.h"
#include "Timeline.h"

#include <QHash>
#include <QSize>
#include <QStringList>

namespace mf {

class Project;

struct TalkSentence {
    Flicks start = 0, end = 0; // source time (first word start, last word end)
    QString text;
    int words = 0;
    bool filler = false;       // only filler words ("Okay.", "Um, yeah.")
    bool repeat = false;       // the same as the sentence before
    double score = 0;          // how much it says (content words, picture)
};

// A clip counts as talking when people speak through much of it.
bool isTalkingClip(const SpeechWords& words, Flicks duration);

// Sentences (very long ones are split at commas), with filler / repeat
// marks and scores. `analysis` (optional) adds the picture quality.
QVector<TalkSentence> talkSentences(const SpeechWords& words, const ClipAnalysis* analysis = nullptr);

struct TalkSegment {
    Flicks from = 0, to = 0; // source time, cut in the pauses
    QString text;            // what is said in it
};
struct TalkPlan {
    QVector<TalkSegment> segments; // in the original order
    Flicks length = 0;
    int sentences = 0, kept = 0, fillers = 0, repeats = 0, asked = 0; // asked: left out because the user said so
    int unclear = 0; // left out because the AI found they say nothing (garbled, cut off, filler)
};
// target <= 0: everything except filler and repeats. The words should be
// aligned to the pauses in the sound (alignWordsToPauses): the cuts go in
// the gaps between sentences. `drop`: sentences matching these are left out;
// `keep`: sentences matching these are kept (asked for by the user).
// `meaning`: the AI's rating of each sentence of talkSentences() (0 = says
// nothing .. 10 = a key point); empty = no AI. 0-1 are left out, the rest
// decide what a shorter version keeps.
TalkPlan planTalk(const SpeechWords& words, Flicks clipDuration, Flicks target, const ClipAnalysis* analysis = nullptr,
                  const QStringList& drop = {}, const QStringList& keep = {}, const QVector<int>& meaning = {});

// Does a sentence match what the user named? Either the words they typed
// are in it ("the gym"), or it is part of a longer text they picked (a
// whole "Sentence 3" of the show, which may hold several sentences).
bool talkTextMatches(const QString& sentence, const QString& asked);

// ---- the timeline
struct TalkInput {
    QVector<std::pair<QString, TalkPlan>> talks; // media id -> plan, in order
    QStringList cutaways;                        // other clips / photos (shown over the talk, voice continues)
    QHash<QString, ClipAnalysis> analyses;       // best part of cutaway videos
    QString musicId;                             // optional
    QString title;                               // optional
    QSize canvas{1080, 1920};
    Rational fps{30, 1};
};
struct TalkResult {
    QVector<Track> tracks;
    Flicks duration = 0;
    QHash<QString, QString> clipText; // talk picture clip id -> what is said (for the show)
};
TalkResult buildTalkTracks(const TalkInput& in, const Project& project);

} // namespace mf
