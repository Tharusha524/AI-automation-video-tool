#include "EditWishes.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringList>

#include <initializer_list>

namespace mf {

namespace {

using Kind = EditWish::Kind;

bool has(const QString& c, std::initializer_list<const char*> words)
{
    for (const char* w : words) {
        const QRegularExpression re(QStringLiteral("(^|[^a-z0-9'])%1($|[^a-z0-9'])")
                                        .arg(QRegularExpression::escape(QString::fromLatin1(w))));
        if (re.match(c).hasMatch())
            return true;
    }
    return false;
}

const QHash<QString, double>& numberWords()
{
    static const QHash<QString, double> n{
        {"a", 1}, {"an", 1}, {"one", 1}, {"two", 2}, {"three", 3}, {"four", 4}, {"five", 5}, {"six", 6},
        {"seven", 7}, {"eight", 8}, {"nine", 9}, {"ten", 10}, {"eleven", 11}, {"twelve", 12}, {"fifteen", 15},
        {"twenty", 20}, {"thirty", 30}, {"forty", 40}, {"fifty", 50}, {"sixty", 60}, {"ninety", 90}};
    return n;
}

// "30 seconds", "45s", "1.5 minutes", "thirty seconds", "a minute", "half a minute".
double secondsIn(const QString& c)
{
    if (c.contains(QLatin1String("half a minute")))
        return 30;
    if (c.contains(QLatin1String("a minute and a half")) || c.contains(QLatin1String("one and a half minute")))
        return 90;
    static const QRegularExpression digits(QStringLiteral(R"((\d+(?:\.\d+)?)\s*(seconds?|secs?|s|minutes?|mins?|m)\b)"));
    if (const auto m = digits.match(c); m.hasMatch()) {
        const double v = m.captured(1).toDouble();
        return m.captured(2).startsWith('m') ? v * 60 : v;
    }
    static const QRegularExpression words(QStringLiteral(R"(\b([a-z]+)(?:[\s-]([a-z]+))?\s+(seconds?|secs?|minutes?|mins?)\b)"));
    for (auto it = words.globalMatch(c); it.hasNext();) {
        const auto m = it.next();
        double v = 0;
        if (numberWords().contains(m.captured(1)))
            v = numberWords().value(m.captured(1)) + numberWords().value(m.captured(2), 0);
        else if (numberWords().contains(m.captured(2)))
            v = numberWords().value(m.captured(2));
        if (v > 0)
            return m.captured(3).startsWith('m') ? v * 60 : v;
    }
    return 0;
}

// "sentence 3", "part number 2", "the first sentence", "the last part": 1-based, -1 = last.
int sentenceIn(const QString& c)
{
    static const QHash<QString, int> ordinals{{"first", 1}, {"second", 2}, {"third", 3}, {"fourth", 4}, {"fifth", 5},
                                              {"sixth", 6}, {"seventh", 7}, {"eighth", 8}, {"ninth", 9}, {"tenth", 10},
                                              {"last", -1}};
    static const QRegularExpression after(QStringLiteral(R"(\b(?:sentence|part|bit|line|clip)\s+(?:number\s+|no\.?\s*)?(\d+|[a-z]+)\b)"));
    if (const auto m = after.match(c); m.hasMatch()) {
        bool ok = false;
        const int v = m.captured(1).toInt(&ok);
        if (ok)
            return v;
        if (numberWords().contains(m.captured(1)) && m.captured(1) != QLatin1String("a"))
            return int(numberWords().value(m.captured(1)));
    }
    static const QRegularExpression before(QStringLiteral(R"(\b(first|second|third|fourth|fifth|sixth|seventh|eighth|ninth|tenth|last)\s+(?:sentence|part|bit|line|clip)\b)"));
    if (const auto m = before.match(c); m.hasMatch())
        return ordinals.value(m.captured(1));
    return 0;
}

// "the part about the gym" -> "the gym"; "where he says thank you" -> "thank you".
QString topicIn(const QString& c)
{
    static const QRegularExpression about(QStringLiteral(R"(\b(?:about|on|regarding)\s+(.+)$)"));
    static const QRegularExpression says(QStringLiteral(
        R"(\b(?:where|when)\s+(?:he|she|they|i|we|you|someone|somebody|the \w+)\s+(?:says?|said|talks? about|talked about|mentions?|mentioned|asks?|asked)\s+(?:about\s+)?(.+)$)"));
    QString t;
    if (const auto m = says.match(c); m.hasMatch())
        t = m.captured(1);
    else if (const auto m2 = about.match(c); m2.hasMatch())
        t = m2.captured(1);
    t = t.trimmed();
    static const QRegularExpression lead(QStringLiteral(R"(^(the|a|an|his|her|their|my|our)\s+)"));
    t.remove(lead);
    return t.trimmed();
}

const QVector<std::pair<const char*, quint32>>& colours()
{
    static const QVector<std::pair<const char*, quint32>> c{
        {"light blue", 0xFF7FD4FF}, {"white", 0xFFFFFFFF}, {"black", 0xFF000000}, {"yellow", 0xFFFFE135},
        {"red", 0xFFFF3B30}, {"green", 0xFF34C759}, {"blue", 0xFF2F80FF}, {"orange", 0xFFFF9500},
        {"pink", 0xFFFF5FA2}, {"purple", 0xFFAF52DE}, {"cyan", 0xFF32D7F0}, {"gold", 0xFFFFC94A},
        {"grey", 0xFFB0B0B0}, {"gray", 0xFFB0B0B0}};
    return c;
}

// The look: effects, particles and movement by everyday words.
struct LookWord {
    const char* id;
    std::initializer_list<const char*> words;
    const char* name;
};
const std::initializer_list<LookWord>& effectWords()
{
    static const std::initializer_list<LookWord> e{
        {"bw", {"blackandwhite", "b&w", "b/w", "bw", "monochrome", "grayscale", "greyscale", "mono", "noir"}, "black and white"},
        {"vintage", {"vintage", "retro", "old film", "old-school", "old school", "film look", "old"}, "vintage"},
        {"warm", {"warm", "warmer", "golden", "sunny", "orange tone"}, "warm colours"},
        {"cool", {"cool", "cooler", "cold", "colder", "blue tone", "bluish"}, "cool colours"},
        {"bright", {"brighter", "bright", "lighter", "too dark", "more light"}, "brighter"},
        {"glow", {"glow", "glowing", "dreamy", "soft glow", "bloom"}, "glow"},
        {"vignette", {"vignette", "dark edges", "darker edges", "dark corners"}, "dark edges (vignette)"},
        {"grain", {"grain", "grainy", "film grain", "noise"}, "film grain"}};
    return e;
}
const std::initializer_list<LookWord>& particleWords()
{
    static const std::initializer_list<LookWord> p{
        {"confetti", {"confetti", "celebration", "party popper"}, "confetti"},
        {"snow", {"snow", "snowing", "snowflakes", "snowflake", "snowy"}, "snow"},
        {"sparks", {"sparks", "spark", "sparkle", "sparkles", "sparkly", "glitter", "particles"}, "sparkles"},
        {"embers", {"embers", "ember", "fire", "fiery", "flames"}, "embers"},
        {"dust", {"dust", "dusty", "floating dust"}, "dust"},
        {"rain", {"rain", "raining", "rainy", "raindrops"}, "rain"},
        {"bubbles", {"bubbles", "bubble"}, "bubbles"},
        {"stars", {"stars", "star", "starry", "twinkle", "twinkles"}, "stars"}};
    return p;
}
bool hasAny(const QString& c, std::initializer_list<const char*> words) { return has(c, words); }

enum class Subject { None, Captions, Music };

bool aboutCaptions(const QString& c) { return has(c, {"caption", "captions", "subtitle", "subtitles", "subs", "text", "words", "letters"}); }
bool aboutMusic(const QString& c) { return has(c, {"music", "song", "songs", "soundtrack", "bgm", "track", "audio"}); }
bool removeWord(const QString& c)
{
    return has(c, {"remove", "delete", "cut", "drop", "skip", "take out", "leave out", "get rid of", "no", "without", "off",
                   "hide", "lose", "kill", "disable", "turn off", "mute", "stop"});
}

EditWish make(Kind k, const QString& understood)
{
    EditWish w;
    w.kind = k;
    w.understood = understood;
    return w;
}

QString shown(const QString& t, int max = 50)
{
    return t.size() > max ? t.left(max - 1).trimmed() + QStringLiteral("…") : t;
}

} // namespace

QStringList wishExamples()
{
    return {QStringLiteral("make it 30 seconds"), QStringLiteral("bigger captions and make them yellow"),
            QStringLiteral("remove sentence 3"), QStringLiteral("cut the part about the weather"),
            QStringLiteral("start with the part about the gym"), QStringLiteral("music quieter"),
            QStringLiteral("make it vertical for TikTok"), QStringLiteral("title \"MEAL PLAN\""),
            QStringLiteral("try another style"), QStringLiteral("blur the background"),
            QStringLiteral("put \"MEAL PLAN\" behind me"), QStringLiteral("black and white"), QStringLiteral("add confetti"),
            QStringLiteral("logo top left"), QStringLiteral("slow zoom"), QStringLiteral("undo")};
}

QVector<EditWish> understandWishes(const QString& prompt)
{
    // Quoted text stays as typed; the rest is read in lower case.
    QStringList quotes;
    QString p = prompt;
    p.replace(QChar(0x201C), QLatin1Char('"')).replace(QChar(0x201D), QLatin1Char('"'));
    p.replace(QChar(0x2018), QLatin1Char('\'')).replace(QChar(0x2019), QLatin1Char('\''));
    static const QRegularExpression quoted(QStringLiteral(R"re("([^"]+)"|(?:^|\s)'([^']+)'(?=\s|$|[,.;!?]))re"));
    QString work;
    int last = 0;
    for (auto it = quoted.globalMatch(p); it.hasNext();) {
        const auto m = it.next();
        work += p.mid(last, m.capturedStart() - last);
        work += QStringLiteral(" QUOTE%1 ").arg(quotes.size());
        quotes << (m.captured(1).isEmpty() ? m.captured(2) : m.captured(1)).trimmed();
        last = m.capturedEnd();
    }
    work += p.mid(last);
    static const QRegularExpression bw(QStringLiteral(R"(\bblack\s*(?:and|&|n)\s*white\b)"), QRegularExpression::CaseInsensitiveOption);
    work.replace(bw, QStringLiteral("blackandwhite"));
    static const QRegularExpression split(QStringLiteral(R"(\s*(?:,|;|\.(?:\s|$)|\band then\b|\bthen\b|\balso\b|\band\b|\bplus\b)\s*)"),
                                          QRegularExpression::CaseInsensitiveOption);
    const QStringList clauses = work.split(split, Qt::SkipEmptyParts);

    QVector<EditWish> out;
    Subject lastSubject = Subject::None;
    for (const QString& raw : clauses) {
        QString c = raw.trimmed();
        if (c.isEmpty())
            continue;
        // The quote in this clause (if any), and the clause in lower case without it.
        QString quote;
        static const QRegularExpression qref(QStringLiteral(R"(QUOTE(\d+))"));
        if (const auto m = qref.match(c); m.hasMatch())
            quote = quotes.value(m.captured(1).toInt());
        c = c.toLower();
        c.replace(QRegularExpression(QStringLiteral(R"(quote\d+)")), QString());
        c = c.simplified();
        static const QRegularExpression politeness(QStringLiteral(R"(^(please|can you|could you|i want( you)? to|i want|i'd like( you)? to|let's|lets|just|now)\s+)"));
        while (politeness.match(c).hasMatch())
            c.remove(politeness);
        c.remove(QRegularExpression(QStringLiteral(R"(\s*please$)")));
        static const QRegularExpression thanks(QStringLiteral(R"(^(thanks|thank you)( so much| very much| a lot)?$)"));
        if ((c.isEmpty() || thanks.match(c).hasMatch()) && quote.isEmpty())
            continue;

        // Undo.
        if (has(c, {"undo", "go back", "revert", "cancel that", "change it back", "put it back"})) {
            out << make(Kind::Undo, QStringLiteral("Undo the last change"));
            continue;
        }

        // Parts of a talk: remove / start with.
        const bool startWith = has(c, {"start with", "begin with", "open with", "starts with", "begins with", "put first", "move to the start", "move to the beginning"});
        const bool remove = removeWord(c) && !startWith;
        const int sentence = sentenceIn(c);
        const QString topic = !quote.isEmpty() ? quote : topicIn(c);
        if ((startWith || remove) && !has(c, {"title"}) && (sentence != 0 || (!topic.isEmpty() && (startWith || has(c, {"about", "part", "bit", "sentence", "where", "when"}) || !quote.isEmpty())))) {
            EditWish w;
            w.kind = startWith ? Kind::StartWith : Kind::DropPart;
            w.sentence = sentence;
            w.text = sentence != 0 ? QString() : topic;
            const QString what = sentence == -1  ? QStringLiteral("the last sentence")
                                 : sentence > 0 ? QStringLiteral("sentence %1").arg(sentence)
                                                : QStringLiteral("the part about “%1”").arg(shown(topic));
            w.understood = startWith ? QStringLiteral("Start with %1").arg(what) : QStringLiteral("Remove %1").arg(what);
            out << w;
            continue;
        }

        // Title.
        if (has(c, {"title", "heading", "headline"})) {
            if (removeWord(c) && quote.isEmpty()) {
                out << make(Kind::NoTitle, QStringLiteral("No title"));
                continue;
            }
            QString t = quote;
            if (t.isEmpty()) {
                static const QRegularExpression said(QStringLiteral(R"(\b(?:title|heading|headline)\s*(?::|to|called|saying|as|=)?\s+(.+)$)"));
                if (const auto m = said.match(raw.trimmed().toLower()); m.hasMatch())
                    t = raw.trimmed().right(m.capturedLength(1)).trimmed();
            }
            if (!t.isEmpty()) {
                EditWish w = make(Kind::Title, QStringLiteral("Title “%1”").arg(shown(t)));
                w.text = t;
                out << w;
                continue;
            }
        }

        // Text behind the people.
        const bool behindWord = has(c, {"behind", "in back of"}) && !has(c, {"background"});
        // (Unquoted words count as text when they are written in capitals: add MEAL PLAN behind me.)
        static const QRegularExpression capitals(QStringLiteral(R"(\b[A-Z][A-Z0-9'!]+(?:\s+[A-Z0-9'!]+)*\s+(?:behind|BEHIND)\b)"));
        if (behindWord && (!quote.isEmpty() || capitals.match(raw).hasMatch() ||
                           has(c, {"text", "word", "words", "title", "name", "write", "writing", "saying", "says", "letters"}))) {
            if (removeWord(c) && quote.isEmpty()) {
                out << make(Kind::NoTextBehind, QStringLiteral("No text behind the people"));
                continue;
            }
            QString t = quote;
            if (t.isEmpty()) {
                // add MEAL PLAN behind me / behind them saying MEAL PLAN
                static const QRegularExpression before(QStringLiteral(R"(^(?:please\s+)?(?:add|put|write|place|show|type)\s+(?:the\s+)?(?:(?:text|word|words|title)\s+)?(.+?)\s+(?:behind|in back of)\b)"),
                                                       QRegularExpression::CaseInsensitiveOption);
                static const QRegularExpression after(QStringLiteral(R"(\b(?:saying|that says|which says|reading|says|:)\s+(.+)$)"),
                                                      QRegularExpression::CaseInsensitiveOption);
                const QString r = raw.trimmed();
                if (const auto m = after.match(r); m.hasMatch())
                    t = m.captured(1).trimmed();
                else if (const auto m2 = before.match(r); m2.hasMatch())
                    t = m2.captured(1).trimmed();
                static const QRegularExpression vague(QStringLiteral(R"(^(?:a|an|some|the|my|big)?\s*(?:text|word|words|title|something|it|name)?$)"),
                                                      QRegularExpression::CaseInsensitiveOption);
                static const QRegularExpression forSecs(QStringLiteral(R"(\s+for\s+.*$)"), QRegularExpression::CaseInsensitiveOption);
                t.remove(forSecs);
                if (vague.match(t).hasMatch())
                    t.clear();
            }
            EditWish w = make(Kind::TextBehind, t.isEmpty() ? QStringLiteral("Text behind the people")
                                                            : QStringLiteral("“%1” behind the people").arg(shown(t)));
            w.text = t;
            if (has(c, {"for"}))
                w.seconds = secondsIn(c);
            out << w;
            continue;
        }

        // Background (not "background music").
        if (has(c, {"background", "backgrounds", "bg", "backdrop", "behind me", "behind them", "behind him", "behind her"}) &&
            !has(c, {"background music", "bg music", "bgm", "noise", "sound", "sounds", "voice"}) && !aboutMusic(c)) {
            EditWish w = make(Kind::Background, QString());
            static const QRegularExpression hex(QStringLiteral(R"(#([0-9a-f]{6})\b)"));
            const auto hm = hex.match(c);
            quint32 colour = hm.hasMatch() ? 0xFF000000u | hm.captured(1).toUInt(nullptr, 16) : 0;
            QString colourName = hm.hasMatch() ? QStringLiteral("#") + hm.captured(1) : QString();
            for (const auto& [name, argb] : colours())
                if (!colour && has(c, {name})) {
                    colour = argb;
                    colourName = QString::fromLatin1(name);
                }
            if (has(c, {"blur", "blurry", "blurred", "blurring", "soft", "out of focus", "bokeh"})) {
                w.background = 1;
                w.understood = QStringLiteral("Blur the background");
            } else if (colour) {
                w.background = 2;
                w.colour = colour;
                w.understood = QStringLiteral("A %1 background").arg(colourName);
            } else if (has(c, {"original", "normal", "real", "restore", "back to", "keep", "as it was", "put back", "bring back"})) {
                w.background = 0;
                w.understood = QStringLiteral("The original background");
            } else if (has(c, {"picture", "photo", "image", "video", "file", "my own", "custom", "change", "replace", "another",
                               "new", "different", "swap", "beach", "city", "studio", "add"})) {
                w.background = 3;
                w.text = quote;
                w.understood = QStringLiteral("A new background (a picture or video)");
            } else if (removeWord(c) || has(c, {"plain", "simple", "clean", "solid"})) {
                w.background = 2;
                w.understood = QStringLiteral("Remove the background (plain colour)");
            } else {
                w.background = 1;
                w.understood = QStringLiteral("Blur the background");
            }
            out << w;
            continue;
        }

        // Logo / watermark.
        if (has(c, {"logo", "watermark", "brand", "branding"})) {
            if (removeWord(c)) {
                out << make(Kind::NoLogo, QStringLiteral("No logo"));
                continue;
            }
            EditWish w = make(Kind::Logo, QString());
            const bool left = has(c, {"left"}), bottom = has(c, {"bottom", "lower", "down"});
            w.corner = (bottom ? 2 : 0) + (left ? 0 : 1);
            static const char* cornerNames[] = {"top left", "top right", "bottom left", "bottom right"};
            w.text = quote;
            w.understood = QStringLiteral("Logo in the %1 corner").arg(QString::fromLatin1(cornerNames[w.corner]));
            out << w;
            continue;
        }

        if (!aboutMusic(c) && !aboutCaptions(c)) {
            // Effects.
            if (has(c, {"no effects", "no effect", "no filter", "no filters", "remove the effects", "remove effects",
                        "remove the filter", "remove the filters", "normal colours", "normal colors", "original colours", "original colors"})) {
                out << make(Kind::NoEffects, QStringLiteral("No effects"));
                continue;
            }
            const LookWord* effect = nullptr;
            for (const LookWord& e : effectWords())
                if (!effect && hasAny(c, e.words))
                    effect = &e;
            if (effect && !(QLatin1String(effect->id) == QLatin1String("vintage") && has(c, {"old"}) && !has(c, {"look", "style", "film", "feel", "make it"}))) {
                EditWish w = make(Kind::Effect, QString());
                w.text = QString::fromLatin1(effect->id);
                w.off = removeWord(c);
                w.understood = (w.off ? QStringLiteral("Remove %1") : QStringLiteral("Effect: %1")).arg(QString::fromLatin1(effect->name));
                out << w;
                continue;
            }
            // Particles.
            const LookWord* particle = nullptr;
            for (const LookWord& p : particleWords())
                if (!particle && hasAny(c, p.words))
                    particle = &p;
            if (particle) {
                EditWish w = make(Kind::Particles, QString());
                if (removeWord(c)) {
                    w.understood = QStringLiteral("No %1").arg(QString::fromLatin1(particle->name));
                } else {
                    w.text = QString::fromLatin1(particle->id);
                    w.understood = QStringLiteral("Add %1").arg(QString::fromLatin1(particle->name));
                }
                out << w;
                continue;
            }
            // Movement.
            if (!has(c, {"slow motion", "slow-mo", "slowmo"})) {
                const bool shake = has(c, {"shake", "shaky", "shaking", "camera shake", "handheld"});
                const bool zoom = has(c, {"zoom", "zooming", "zoom in", "ken burns", "movement", "moving", "motion", "move", "dynamic", "push in"});
                if (shake || zoom) {
                    EditWish w = make(Kind::Motion, QString());
                    if (removeWord(c) || has(c, {"still", "steady", "static"})) {
                        w.understood = QStringLiteral("No movement");
                    } else {
                        w.text = shake ? QStringLiteral("shake") : QStringLiteral("zoom");
                        w.understood = shake ? QStringLiteral("Camera shake") : QStringLiteral("Slow zoom");
                    }
                    out << w;
                    continue;
                }
                if (has(c, {"still", "steady", "static", "stop moving", "no movement"})) {
                    out << make(Kind::Motion, QStringLiteral("No movement"));
                    continue;
                }
            }
            if (has(c, {"effect", "effects", "filter", "filters"})) {
                EditWish w = make(Kind::Unknown, QStringLiteral("Which effect? black and white, vintage, warm, cool, bright, glow, dark edges, film grain"));
                w.text = raw.trimmed();
                out << w;
                continue;
            }
        }

        // Things Auto Edit can't do yet.
        if (has(c, {"in front of", "green screen", "sticker", "stickers", "emoji", "emojis", "object", "objects", "shape", "shapes",
                    "arrow", "arrows", "animation", "animations", "animate", "transition", "transitions", "slow motion", "slow-mo",
                    "slowmo", "speed up", "colour grade", "color grade"}) &&
            !has(c, {"background music"})) {
            EditWish w = make(Kind::NotYet, QStringLiteral("“%1”: Auto Edit can't do this yet").arg(shown(raw.trimmed())));
            w.text = raw.trimmed();
            out << w;
            continue;
        }

        Subject subject = aboutMusic(c) ? Subject::Music : aboutCaptions(c) ? Subject::Captions : Subject::None;
        const bool explicitSubject = subject != Subject::None;
        if (!explicitSubject)
            subject = lastSubject;
        const double amount = has(c, {"much", "a lot", "way", "lot", "really", "very", "double"}) ? 2 : has(c, {"bit", "little", "slightly", "tad"}) ? 0.5 : 1;
        const bool more = has(c, {"bigger", "larger", "big", "huge", "increase", "grow"});
        const bool less = has(c, {"smaller", "small", "tiny", "decrease", "shrink"});

        // Music.
        if (subject == Subject::Music) {
            EditWish w;
            if (has(c, {"change", "another", "different", "new", "replace", "swap", "other"}))
                w = make(Kind::MusicChange, QStringLiteral("Change the music (choose a song)"));
            else if (has(c, {"quieter", "lower", "softer", "down", "reduce", "decrease", "less", "too loud", "quiet", "soft"}))
                w = make(Kind::MusicQuieter, QStringLiteral("Music quieter"));
            else if (has(c, {"louder", "up", "increase", "more", "too quiet", "too soft", "loud", "raise", "boost"}))
                w = make(Kind::MusicLouder, QStringLiteral("Music louder"));
            else if (removeWord(c))
                w = make(Kind::MusicOff, QStringLiteral("No music"));
            if (w.kind != Kind::Unknown) {
                w.amount = amount;
                out << w;
                lastSubject = Subject::Music;
                continue;
            }
        }

        // Captions.
        if (subject == Subject::Captions) {
            EditWish w;
            for (const auto& [name, argb] : colours())
                if (w.kind == Kind::Unknown && has(c, {name})) {
                    w = make(Kind::CaptionColour, QStringLiteral("Captions %1").arg(QString::fromLatin1(name)));
                    w.colour = argb;
                }
            if (w.kind == Kind::Unknown) {
                if (more)
                    w = make(Kind::CaptionsBigger, QStringLiteral("Bigger captions"));
                else if (less)
                    w = make(Kind::CaptionsSmaller, QStringLiteral("Smaller captions"));
                else if (has(c, {"higher", "up", "raise", "top", "upper"}))
                    w = make(Kind::CaptionsHigher, QStringLiteral("Captions higher"));
                else if (has(c, {"lower", "down", "bottom"}))
                    w = make(Kind::CaptionsLower, QStringLiteral("Captions lower"));
                else if (removeWord(c))
                    w = make(Kind::CaptionsOff, QStringLiteral("No captions"));
                else if (has(c, {"add", "show", "on", "turn on", "enable", "put", "want", "with"}) && explicitSubject)
                    w = make(Kind::CaptionsOn, QStringLiteral("Captions on"));
            }
            if (w.kind != Kind::Unknown) {
                w.amount = amount;
                out << w;
                lastSubject = Subject::Captions;
                continue;
            }
        }

        // Format (before length: "shorts" is a format, "shorter" a length).
        if (has(c, {"vertical", "portrait", "9:16", "tiktok", "tik tok", "reels", "reel", "shorts", "story", "stories"})) {
            EditWish w = make(Kind::Format, QStringLiteral("Vertical 9:16"));
            w.format = 2;
            out << w;
            continue;
        }
        if (has(c, {"landscape", "horizontal", "16:9", "youtube", "widescreen", "wide", "tv"})) {
            EditWish w = make(Kind::Format, QStringLiteral("Landscape 16:9"));
            w.format = 1;
            out << w;
            continue;
        }

        // Style.
        if (has(c, {"another style", "different style", "other style", "new style", "change the style", "change style",
                    "another look", "different look", "new look", "something else", "try again", "another way"})) {
            out << make(Kind::OtherStyle, QStringLiteral("Another style"));
            continue;
        }
        {
            EditWish w;
            if (has(c, {"product", "products", "shop", "sale", "selling"}))
                w = make(Kind::Style, QStringLiteral("Product style")), w.style = QStringLiteral("product-ad");
            else if (has(c, {"slideshow", "event", "wedding", "party", "holiday", "trip", "birthday", "memories"}))
                w = make(Kind::Style, QStringLiteral("Event / slideshow style")), w.style = QStringLiteral("event-slideshow");
            else if (has(c, {"social", "promo", "advert", "advertisement", "instagram"}))
                w = make(Kind::Style, QStringLiteral("Social ad style")), w.style = QStringLiteral("social-ad");
            else if (has(c, {"interview", "talk", "talking", "vlog", "podcast", "sentences", "speech"}))
                w = make(Kind::Style, QStringLiteral("Talking video (by the sentences)")), w.style = QStringLiteral("talk");
            if (w.kind != Kind::Unknown && (has(c, {"style", "look", "like", "into", "as", "make it", "make", "turn", "use", "a", "an"}))) {
                out << w;
                continue;
            }
        }

        // Length.
        if (const double s = secondsIn(c); s > 0) {
            EditWish w = make(Kind::LengthSeconds, QStringLiteral("Make it about %1 s long").arg(s, 0, 'f', s < 10 ? 1 : 0));
            w.seconds = s;
            out << w;
            continue;
        }
        if (has(c, {"full", "whole", "everything", "all of it", "complete", "entire", "nothing cut", "don't cut"})) {
            out << make(Kind::FullLength, QStringLiteral("The full length (everything worth keeping)"));
            continue;
        }
        if (has(c, {"shorter", "shorten", "too long", "cut it down", "trim", "less long", "short", "quicker", "tighter", "reduce the length"})) {
            EditWish w = make(Kind::Shorter, amount > 1 ? QStringLiteral("Much shorter") : QStringLiteral("Shorter"));
            w.amount = amount;
            out << w;
            continue;
        }
        if (has(c, {"longer", "lengthen", "too short", "extend", "more of it", "long"})) {
            EditWish w = make(Kind::Longer, amount > 1 ? QStringLiteral("Much longer") : QStringLiteral("Longer"));
            w.amount = amount;
            out << w;
            continue;
        }
        // A caption / music word with nothing to do, or anything else.
        EditWish w = make(Kind::Unknown, QStringLiteral("“%1”: I didn't understand this").arg(shown(raw.trimmed().replace(qref, quote))));
        w.text = raw.trimmed();
        out << w;
    }
    return out;
}

} // namespace mf
