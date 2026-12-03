#pragma once
// The editing "brain": what a small language model is asked, the form its
// answer must take (a grammar, so it is always valid JSON) and how the
// answer is read. Pure functions; AiService::chat() runs the model.
//
// AI decides *what* (which sentences matter, what a typed wish means);
// the rules elsewhere do *how* (exact cuts in the pauses, timing, layout).

#include "EditWishes.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace mf {

struct BrainAsk {
    QString system;
    QString user;
    QString grammar; // GBNF
    int maxTokens = 256;
};

// How much each sentence of a talk adds, 0 (says nothing: garbled,
// cut off, filler, a repeat) .. 10 (a key point).
BrainAsk rateSentencesAsk(const QStringList& sentences);
// The ratings in order; empty when the answer does not fit.
QVector<int> parseRatings(const QString& answer, int count);

// A typed wish in any words or language -> short standard commands from a
// fixed list ("much shorter", "captions yellow", "remove sentence 3",
// "put \"MEAL PLAN\" behind me"), which the rules (understandWishes) then
// carry out. sentences: the talk as it is now, so a part can be named by
// its number.
BrainAsk wishesAsk(const QString& prompt, const QStringList& sentences);
// The commands of the answer (also kept in plain words in `commands`).
QVector<EditWish> wishesFromAnswer(const QString& answer, QStringList* commands = nullptr);

// The style and the look of a new Auto Edit, chosen from what the clips
// show and what is said (`description`, see describeClips). `styles`: the
// styles that fit (the format decides some): "event-slideshow",
// "product-ad", "social-ad", or just "talk".
struct LookChoice {
    bool valid = false;
    QString why;        // one short sentence, for the report
    QString style;
    QString colour;     // "" or bw, vintage, warm, cool, bright
    QString extra;      // "" or glow, vignette, grain
    QString particles;  // "" or a particle preset id
    QString motion;     // "" or zoom
    QStringList effects() const; // colour + extra, as AutoEditRequest::effects
    QString summary() const;     // "warm colours, slow zoom" ("" = natural look)
};
BrainAsk lookAsk(const QString& description, const QStringList& styles);
LookChoice parseLook(const QString& answer, const QStringList& styles);

// Things a clip may show, for CLIP (the best two per clip become its words).
const QStringList& sceneWords();
struct ClipWords {
    bool video = true;
    double seconds = 0;
    bool vertical = false;
    QStringList shows;  // from sceneWords()
    int people = 0;     // most faces seen at once (-1 = not known)
    double quality = 0; // 0..1
};
// Plain words for the brain: the clips, what is said, music and title.
QString describeClips(const QVector<ClipWords>& clips, const QString& speech, bool music, const QString& title);

} // namespace mf
