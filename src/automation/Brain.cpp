#include "Brain.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace mf {

BrainAsk rateSentencesAsk(const QStringList& sentences)
{
    BrainAsk a;
    a.system = QStringLiteral(
        "You are an expert video editor. You read what people say in a recorded video (speech recognition, "
        "so some words may be wrong) and judge it like a viewer would.");
    QString list;
    for (int i = 0; i < sentences.size(); ++i)
        list += QStringLiteral("%1. %2\n").arg(i + 1).arg(sentences[i].simplified());
    a.user = QStringLiteral(
                 "Rate each numbered sentence for the final video, from 0 to 10:\n"
                 "10 = a key point, or interesting, funny or emotional\n"
                 "6 = useful, ordinary\n"
                 "3 = weak: small talk, unclear\n"
                 "0 = says nothing: garbled or nonsense words, cut off in the middle, "
                 "a repeat of an earlier sentence, only filler\n"
                 "Greetings and thanks to the viewer are fine (5).\n\n"
                 "Sentences:\n%1\n"
                 "Answer with %2 ratings, in order.")
                 .arg(list)
                 .arg(sentences.size());
    // Exactly one rating per sentence.
    QString items = QStringLiteral("r");
    for (int i = 1; i < sentences.size(); ++i)
        items += QStringLiteral(" \",\" r");
    a.grammar = QStringLiteral("root ::= \"{\\\"ratings\\\":[\" %1 \"]}\"\nr ::= \"10\" | [0-9]\n").arg(items);
    a.maxTokens = int(sentences.size()) * 3 + 16;
    return a;
}

QVector<int> parseRatings(const QString& answer, int count)
{
    const QJsonArray arr = QJsonDocument::fromJson(answer.trimmed().toUtf8()).object().value(QLatin1String("ratings")).toArray();
    if (arr.size() != count)
        return {};
    QVector<int> out;
    for (const QJsonValue& v : arr) {
        if (!v.isDouble())
            return {};
        out << std::clamp(v.toInt(), 0, 10);
    }
    return out;
}

} // namespace mf
