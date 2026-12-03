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

namespace mf {

BrainAsk wishesAsk(const QString& prompt, const QStringList& sentences)
{
    BrainAsk a;
    a.system = QStringLiteral(
        "You turn what a person asks for, in any words or language, into commands for a video editor. "
        "Only these commands exist (N is a number, \"...\" is text in quotes):\n"
        "undo | shorter | much shorter | longer | much longer | make it N seconds | full length\n"
        "bigger captions | much bigger captions | smaller captions | captions higher | captions lower | captions on | "
        "captions off | captions <colour>\n"
        "music quieter | music louder | no music | change the music\n"
        "another style | product style | event slideshow style | social ad style | talking video style | "
        "make it vertical | make it landscape\n"
        "remove sentence N | start with sentence N | remove the part about \"...\" | start with the part about \"...\"\n"
        "title \"...\" | no title | put \"...\" behind me | no text behind\n"
        "blur the background | a <colour> background | the original background | a new background picture | "
        "a plain background\n"
        "logo top left | logo top right | logo bottom left | logo bottom right | no logo\n"
        "<effect> | remove <effect> | no effects  (effects: black and white, vintage, warm colours, cool colours, "
        "brighter, glow, vignette, film grain)\n"
        "add <particles> | no <particles>  (particles: confetti, snow, sparkles, embers, dust, rain, bubbles, stars)\n"
        "slow zoom | camera shake | no movement\n"
        "cannot do: <what>  (for a wish none of these can do)\n"
        "Colours: white, black, yellow, red, green, blue, light blue, orange, pink, purple, cyan, gold, grey.\n"
        "Rules: one command per wish, in the order asked. When a part of the talk is meant, find it in the numbered "
        "sentences and use its number. Text to be written on the video stays exactly as the person wants it (their "
        "language). Leave out greetings and thanks.\n"
        "Example: \"make it way shorter and the subtitles bigger and yellow\" -> "
        "{\"do\":[\"much shorter\",\"bigger captions\",\"captions yellow\"]}\n"
        "Example: \"cut where she talks about the price, and write SALE behind her\" (sentence 4 is about the price) -> "
        "{\"do\":[\"remove sentence 4\",\"put \\\"SALE\\\" behind me\"]}\n"
        "Example: \"add a dancing cat\" -> {\"do\":[\"cannot do: a dancing cat\"]}");
    QString list;
    for (int i = 0; i < sentences.size(); ++i)
        list += QStringLiteral("%1. %2\n").arg(i + 1).arg(sentences[i].simplified());
    a.user = (sentences.isEmpty() ? QString() : QStringLiteral("The sentences of the video now:\n%1\n").arg(list)) +
             QStringLiteral("The person asks: %1").arg(prompt.simplified());
    a.grammar = QStringLiteral(R"GBNF(root ::= "{\"do\":[" ( cmd ( "," cmd )* )? "]}"
cmd ::= "\"" c "\""
c ::= ( "undo" | "shorter" | "much shorter" | "longer" | "much longer" | "make it " num " seconds" | "full length"
  | "bigger captions" | "much bigger captions" | "smaller captions" | "captions higher" | "captions lower"
  | "captions on" | "captions off" | "captions " colour
  | "music quieter" | "music louder" | "no music" | "change the music"
  | "another style" | "product style" | "event slideshow style" | "social ad style" | "talking video style"
  | "make it vertical" | "make it landscape"
  | "remove sentence " num | "start with sentence " num | "remove the part about " q | "start with the part about " q
  | "title " q | "no title" | "put " q " behind me" | "no text behind"
  | "blur the background" | "a " colour " background" | "the original background" | "a new background picture"
  | "a plain background"
  | "logo top left" | "logo top right" | "logo bottom left" | "logo bottom right" | "no logo"
  | effect | "remove " effect | "no effects" | "add " particle | "no " particle
  | "slow zoom" | "camera shake" | "no movement" | "cannot do: " free )
q ::= "\\\"" [^"\\n]{1,40} "\\\""
free ::= [^"\\n]{1,60}
num ::= [1-9] [0-9]? [0-9]?
colour ::= "white" | "black" | "yellow" | "red" | "green" | "blue" | "light blue" | "orange" | "pink" | "purple" | "cyan" | "gold" | "grey"
effect ::= "black and white" | "vintage" | "warm colours" | "cool colours" | "brighter" | "glow" | "vignette" | "film grain"
particle ::= "confetti" | "snow" | "sparkles" | "embers" | "dust" | "rain" | "bubbles" | "stars"
)GBNF");
    a.maxTokens = 160;
    return a;
}

QVector<EditWish> wishesFromAnswer(const QString& answer, QStringList* commands)
{
    QVector<EditWish> out;
    const QJsonArray arr = QJsonDocument::fromJson(answer.trimmed().toUtf8()).object().value(QLatin1String("do")).toArray();
    for (const QJsonValue& v : arr) {
        const QString c = v.toString().trimmed();
        if (c.isEmpty())
            continue;
        if (commands)
            *commands << c;
        if (c.startsWith(QLatin1String("cannot do:"))) {
            EditWish w;
            w.kind = EditWish::Kind::NotYet;
            w.text = c.mid(10).trimmed();
            w.understood = QStringLiteral("“%1”: Auto Edit can't do this yet").arg(w.text);
            out << w;
            continue;
        }
        out << understandWishes(c); // the rules know every command exactly
    }
    return out;
}

} // namespace mf
