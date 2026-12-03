#pragma once
// The editing "brain": what a small language model is asked, the form its
// answer must take (a grammar, so it is always valid JSON) and how the
// answer is read. Pure functions; AiService::chat() runs the model.
//
// AI decides *what* (which sentences matter, what a typed wish means);
// the rules elsewhere do *how* (exact cuts in the pauses, timing, layout).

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

} // namespace mf
