#include "Brain.h"

#include <QHash>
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

namespace mf {

QStringList LookChoice::effects() const
{
    QStringList e;
    if (!colour.isEmpty())
        e << colour;
    if (!extra.isEmpty())
        e << extra;
    return e;
}

QString LookChoice::summary() const
{
    static const QHash<QString, QString> names{{"bw", "black and white"}, {"vintage", "vintage"}, {"warm", "warm colours"},
                                               {"cool", "cool colours"}, {"bright", "brighter"}, {"glow", "glow"},
                                               {"vignette", "dark edges"}, {"grain", "film grain"}, {"sparks", "sparkles"}};
    QStringList parts;
    for (const QString& e : effects())
        parts << names.value(e, e);
    if (!particles.isEmpty())
        parts << names.value(particles, particles);
    if (motion == QLatin1String("zoom"))
        parts << QStringLiteral("slow zoom");
    return parts.join(QStringLiteral(", "));
}

const QStringList& sceneWords()
{
    static const QStringList w{
        "people at a party", "a wedding", "a birthday cake", "a concert or festival", "friends having fun", "a family",
        "a child", "a baby", "a pet dog or cat", "a beach", "mountains", "a city street", "a car", "nature and trees",
        "a sunset", "the sea", "snow and winter", "a gym or a workout", "people playing sports",
        "a person talking to the camera", "an interview", "food on a plate", "a restaurant or a cafe", "a drink",
        "a product close-up", "clothes and fashion", "jewellery", "a shop", "cosmetics or makeup", "a phone or a gadget",
        "a room inside a house", "an office", "a hotel or a resort", "a night scene with lights", "fireworks",
        "a stage performance", "an aerial drone view", "a road trip", "a selfie", "a building"};
    return w;
}

QString describeClips(const QVector<ClipWords>& clips, const QString& speech, bool music, const QString& title)
{
    int videos = 0, vertical = 0;
    double seconds = 0;
    for (const ClipWords& c : clips) {
        videos += c.video;
        vertical += c.vertical;
        seconds += c.seconds;
    }
    QString d = QStringLiteral("%1 clips: %2 videos (%3 s in all), %4 photos; %5.\n")
                    .arg(clips.size())
                    .arg(videos)
                    .arg(seconds, 0, 'f', 0)
                    .arg(clips.size() - videos)
                    .arg(vertical * 2 > clips.size() ? QStringLiteral("mostly vertical") : QStringLiteral("mostly landscape"));
    const int shown = std::min<int>(int(clips.size()), 24);
    for (int i = 0; i < shown; ++i) {
        const ClipWords& c = clips[i];
        QStringList bits;
        if (!c.shows.isEmpty())
            bits << c.shows.join(QStringLiteral(", "));
        if (c.people > 0)
            bits << QStringLiteral("%1 face(s)").arg(c.people);
        if (c.quality < 0.35)
            bits << QStringLiteral("dim or blurry");
        d += QStringLiteral("Clip %1 (%2%3): %4\n")
                 .arg(i + 1)
                 .arg(c.video ? QStringLiteral("video") : QStringLiteral("photo"))
                 .arg(c.video ? QStringLiteral(" %1 s").arg(c.seconds, 0, 'f', 0) : QString())
                 .arg(bits.isEmpty() ? QStringLiteral("not known") : bits.join(QStringLiteral("; ")));
    }
    if (clips.size() > shown)
        d += QStringLiteral("(and %1 more clips)\n").arg(clips.size() - shown);
    QString said = speech.simplified();
    if (said.size() > 700)
        said = said.left(700) + QStringLiteral("…");
    d += said.isEmpty() ? QStringLiteral("Nobody speaks.\n") : QStringLiteral("What people say: %1\n").arg(said);
    d += music ? QStringLiteral("With music.\n") : QStringLiteral("No music.\n");
    if (!title.trimmed().isEmpty())
        d += QStringLiteral("Title: %1\n").arg(title.simplified());
    return d;
}

BrainAsk lookAsk(const QString& description, const QStringList& styles)
{
    BrainAsk a;
    a.system = QStringLiteral(
        "You are a professional video editor with good, simple taste. From a description of the clips (what an image "
        "model saw, so it can be a little wrong) and what people say, you choose the style and the look of the edit.\n"
        "Styles: event-slideshow = people, places, events, trips, sport, memories. product-ad = products, food, "
        "fashion, a shop or a business. social-ad = a short vertical video for TikTok / Reels. talk = an interview or "
        "someone speaking (already decided).\n"
        "colour: none (natural colours; often best, and usually best for people talking and for products), warm "
        "(sunny, happy, food, family), cool (city, tech, night, sport), vintage (memories, old places, nostalgia), bw "
        "(serious, artistic), bright (when the clips are dim).\n"
        "extra: usually none; glow (dreamy: a wedding, a sunset), vignette (focus on a person or a product), grain "
        "(a film or vintage feel).\n"
        "particles: none unless it clearly fits: confetti (a birthday, a party), sparks (a wedding, a celebration, a "
        "night out), snow (winter), stars (night), bubbles (children), embers (fire, a concert), rain, dust.\n"
        "motion: zoom (a slow zoom: good for photos and calm clips) or none (moving clips, sport, people talking).\n"
        "Write why first: one short sentence in English (at most 15 words) about what the video is and the mood.");
    a.user = QStringLiteral("%1\nStyles you can choose: %2.").arg(description.trimmed(), styles.join(QStringLiteral(", ")));
    QStringList alts;
    for (const QString& s : styles)
        alts << QStringLiteral("\"%1\"").arg(s);
    a.grammar = QStringLiteral(R"GBNF(root ::= "{\"why\":\"" why "\",\"style\":\"" style "\",\"colour\":\"" colour "\",\"extra\":\"" extra "\",\"particles\":\"" part "\",\"motion\":\"" motion "\"}"
why ::= [^"\\\n]{5,140}
style ::= %1
colour ::= "none" | "warm" | "cool" | "vintage" | "bw" | "bright"
extra ::= "none" | "glow" | "vignette" | "grain"
part ::= "none" | "confetti" | "sparks" | "snow" | "stars" | "bubbles" | "embers" | "rain" | "dust"
motion ::= "none" | "zoom"
)GBNF")
                    .arg(alts.join(QStringLiteral(" | ")));
    a.maxTokens = 110;
    return a;
}

LookChoice parseLook(const QString& answer, const QStringList& styles)
{
    LookChoice c;
    const QJsonObject o = QJsonDocument::fromJson(answer.trimmed().toUtf8()).object();
    auto field = [&](const char* key, const QStringList& allowed) {
        const QString v = o.value(QLatin1String(key)).toString();
        return allowed.contains(v) ? v : QString();
    };
    c.style = field("style", styles);
    if (c.style.isEmpty())
        return c;
    c.why = o.value(QLatin1String("why")).toString().trimmed();
    while (!c.why.isEmpty() && !c.why.front().isLetterOrNumber())
        c.why.remove(0, 1); // ": A birthday..." -> "A birthday..."
    c.colour = field("colour", {"warm", "cool", "vintage", "bw", "bright"});
    c.extra = field("extra", {"glow", "vignette", "grain"});
    c.particles = field("particles", {"confetti", "sparks", "snow", "stars", "bubbles", "embers", "rain", "dust"});
    c.motion = field("motion", {"zoom"});
    c.valid = true;
    return c;
}

// ---- The story

QString storyKind(const QString& templateIdOrCategory)
{
    const QString c = templateIdOrCategory.toLower();
    if (c.contains(QLatin1String("social")))
        return QStringLiteral("social");
    if (c.contains(QLatin1String("product")) || c.contains(QLatin1String("advert")) || c.contains(QLatin1String("fashion")))
        return QStringLiteral("product");
    return QStringLiteral("event");
}

int storyMaxSkips(int clips) { return clips <= 3 ? 0 : clips / 3; }

namespace {

const QStringList& storyRoleWords()
{
    // In StoryRole order.
    static const QStringList w{"opening", "people", "action", "reaction", "detail", "ending"};
    return w;
}

} // namespace

namespace {

QString storyGuide(const QString& kind)
{
    if (kind == QLatin1String("product"))
        return QStringLiteral("An advert: open with an eye-catching shot, then the product, its details, people using or "
                              "enjoying it, and end on the product or the shop.");
    if (kind == QLatin1String("social"))
        return QStringLiteral("A short vertical video: the most eye-catching clip first (the first second decides if "
                              "people keep watching), then what happens, reactions, and a strong last shot.");
    return QStringLiteral("A highlight video of an event, a trip or a day: open by showing where we are (a wide view "
                          "of the place), then the people, what happens, reactions (smiles, laughing), details, and "
                          "end on a strong, warm shot (a group, a goodbye, a sunset). Keep the time order of an "
                          "event when it matters (a cake is cut after the candles).");
}

const char* kRolesText =
    "Roles: opening (sets the scene), people (who it is about), action (what happens), reaction (smiles, "
    "laughing, people reacting), detail (a close-up, food, things), ending (a strong last shot), skip (adds "
    "nothing: nearly the same as another clip, or dim or blurry with nothing happening).\n";

// "Clip 1 (video, 8 s): a beach, the sea; 2 face(s), smiling; calm; says: "..."" per clip.
QString storyClipList(const QVector<ClipWords>& clips, int n)
{
    QString list;
    for (int i = 0; i < n; ++i) {
        const ClipWords& c = clips[i];
        QStringList bits;
        if (!c.shows.isEmpty())
            bits << c.shows.join(QStringLiteral(", "));
        if (c.people > 0)
            bits << (c.smiles ? QStringLiteral("%1 face(s), smiling") : QStringLiteral("%1 face(s)")).arg(c.people);
        else if (c.people == 0)
            bits << QStringLiteral("no faces");
        if (c.video && c.motion >= 0)
            bits << (c.motion > 0.45 ? QStringLiteral("lots of movement")
                                     : c.motion > 0.2 ? QStringLiteral("some movement") : QStringLiteral("calm"));
        if (c.quality < 0.35)
            bits << QStringLiteral("dim or blurry");
        QString said = c.said.simplified();
        if (said.size() > 120)
            said = said.left(120) + QStringLiteral("…");
        if (!said.isEmpty())
            bits << QStringLiteral("says: \"%1\"").arg(said.replace(QLatin1Char('"'), QLatin1Char('\'')));
        list += QStringLiteral("Clip %1 (%2%3): %4\n")
                    .arg(i + 1)
                    .arg(c.video ? QStringLiteral("video") : QStringLiteral("photo"))
                    .arg(c.video ? QStringLiteral(", %1 s").arg(c.seconds, 0, 'f', 0) : QString())
                    .arg(bits.isEmpty() ? QStringLiteral("not known") : bits.join(QStringLiteral("; ")));
    }
    return list;
}

QString storyRules(int n)
{
    const int skips = storyMaxSkips(n);
    return QStringLiteral("Put all %1 clips in story order, each clip once, with its role. %2"
                          "Then key: the 1 to 3 clips that matter most (they are shown longer).")
        .arg(n)
        .arg(skips > 0 ? QStringLiteral("Mark at most %1 clip(s) skip, only when they add nothing. ").arg(skips)
                       : QStringLiteral("Use every clip (no skip). "));
}

// The story part of an answer: exactly one item per clip, numbers 1..n.
// Returns the root fragment; `rules` gets the extra grammar rules.
QString storyGrammar(int n, QString* rules)
{
    QStringList nums;
    for (int i = n; i >= 1; --i)
        nums << QStringLiteral("\"%1\"").arg(i);
    QString items = QStringLiteral("item");
    for (int i = 1; i < n; ++i)
        items += QStringLiteral(" \",\" item");
    const QString roles = storyMaxSkips(n) > 0
                              ? QStringLiteral("\"opening\" | \"people\" | \"action\" | \"reaction\" | \"detail\" | \"ending\" | \"skip\"")
                              : QStringLiteral("\"opening\" | \"people\" | \"action\" | \"reaction\" | \"detail\" | \"ending\"");
    *rules = QStringLiteral("item ::= \"[\" num \",\\\"\" role \"\\\"]\"\nnum ::= %1\nrole ::= %2\n")
                 .arg(nums.join(QStringLiteral(" | ")), roles);
    return QStringLiteral("\"\\\"story\\\":[\" %1 \"],\\\"key\\\":[\" num (\",\" num){0,2} \"]\"").arg(items);
}

} // namespace

BrainAsk storyAsk(const QVector<ClipWords>& clips, const QString& kind, const QString& title)
{
    BrainAsk a;
    const int n = std::min<int>(int(clips.size()), kStoryMaxClips);
    a.system = QStringLiteral(
                   "You are a professional video editor. From a description of the clips (what an image model saw, so it "
                   "can be a little wrong) and what people say in them, you put the clips in the order that tells the "
                   "best story.\n") +
               QLatin1String(kRolesText) +
               QStringLiteral("Write why first: one short sentence in English (at most 15 words) about the story you tell.");
    a.user = QStringLiteral("%1\n%2 clips, in the order they were filmed or given:\n%3%4%5")
                 .arg(storyGuide(kind))
                 .arg(n)
                 .arg(storyClipList(clips, n))
                 .arg(title.trimmed().isEmpty() ? QString() : QStringLiteral("Title: %1\n").arg(title.simplified()))
                 .arg(storyRules(n));
    QString rules;
    const QString story = storyGrammar(n, &rules);
    a.grammar = QStringLiteral("root ::= \"{\\\"why\\\":\\\"\" why \"\\\",\" %1 \"}\"\n%2why ::= [^\"\\\\\\n]{5,140}\n")
                    .arg(story, rules);
    a.maxTokens = 64 + n * 9 + 12;
    return a;
}

BrainAsk planAsk(const QVector<ClipWords>& clips, const QStringList& styles, bool music, const QString& title)
{
    BrainAsk a;
    const int n = std::min<int>(int(clips.size()), kStoryMaxClips);
    a.system = QStringLiteral(
                   "You are a professional video editor with good, simple taste. From a description of the clips (what "
                   "an image model saw, so it can be a little wrong) and what people say in them, you choose the style "
                   "and the look of the edit, and you put the clips in the order that tells the best story.\n"
                   "Styles: event-slideshow = people, places, events, trips, sport, memories. product-ad = products, "
                   "food, fashion, a shop or a business. social-ad = a short vertical video for TikTok / Reels.\n"
                   "colour: none (natural colours; often best, and usually best for products), warm (sunny, happy, food, "
                   "family), cool (city, tech, night, sport), vintage (memories, old places, nostalgia), bw (serious, "
                   "artistic), bright (when the clips are dim).\n"
                   "extra: usually none; glow (dreamy: a wedding, a sunset), vignette (focus on a person or a product), "
                   "grain (a film or vintage feel).\n"
                   "particles: none unless it clearly fits: confetti (a birthday, a party), sparks (a wedding, a "
                   "celebration, a night out), snow (winter), stars (night), bubbles (children), embers (fire, a "
                   "concert), rain, dust.\n"
                   "motion: zoom (a slow zoom: good for photos and calm clips) or none (moving clips, sport).\n") +
               QLatin1String(kRolesText) +
               QStringLiteral("The story for each style. event-slideshow: %1 product-ad: %2 social-ad: %3\n"
                              "Write why first: one short sentence in English (at most 15 words) about what the video "
                              "is, its mood and its story.")
                   .arg(storyGuide(QStringLiteral("event")), storyGuide(QStringLiteral("product")),
                        storyGuide(QStringLiteral("social")));
    int videos = 0, vertical = 0;
    for (int i = 0; i < n; ++i) {
        videos += clips[i].video;
        vertical += clips[i].vertical;
    }
    a.user = QStringLiteral("%1 clips (%2 videos, %3 photos), %4, %5.\n%6"
                            "The clips, in the order they were filmed or given:\n%7"
                            "Styles you can choose: %8.\n%9")
                 .arg(n)
                 .arg(videos)
                 .arg(n - videos)
                 .arg(vertical * 2 > n ? QStringLiteral("mostly vertical") : QStringLiteral("mostly landscape"))
                 .arg(music ? QStringLiteral("with music") : QStringLiteral("no music"))
                 .arg(title.trimmed().isEmpty() ? QString() : QStringLiteral("Title: %1\n").arg(title.simplified()))
                 .arg(storyClipList(clips, n))
                 .arg(styles.join(QStringLiteral(", ")))
                 .arg(storyRules(n));
    QStringList alts;
    for (const QString& st : styles)
        alts << QStringLiteral("\"%1\"").arg(st);
    QString rules;
    const QString story = storyGrammar(n, &rules);
    a.grammar = QStringLiteral(R"GBNF(root ::= "{\"why\":\"" why "\",\"style\":\"" style "\",\"colour\":\"" colour "\",\"extra\":\"" extra "\",\"particles\":\"" part "\",\"motion\":\"" motion "\"," %1 "}"
why ::= [^"\\\n]{5,140}
style ::= %2
colour ::= "none" | "warm" | "cool" | "vintage" | "bw" | "bright"
extra ::= "none" | "glow" | "vignette" | "grain"
part ::= "none" | "confetti" | "sparks" | "snow" | "stars" | "bubbles" | "embers" | "rain" | "dust"
motion ::= "none" | "zoom"
)GBNF")
                    .arg(story, alts.join(QStringLiteral(" | "))) +
                rules;
    a.maxTokens = 110 + n * 9 + 12;
    return a;
}

EditPlan parsePlan(const QString& answer, const QStringList& styles, int count)
{
    EditPlan p;
    p.look = parseLook(answer, styles);
    p.story = parseStory(answer, count);
    p.story.why = p.look.why;
    p.valid = p.look.valid;
    return p;
}

StoryChoice storyFor(const StoryChoice& planned, const QStringList& plannedIds, const QStringList& now)
{
    StoryChoice c;
    if (!planned.valid || now.isEmpty())
        return c;
    QVector<bool> used(now.size(), false);
    for (const StoryChoice::Item& it : planned.items) {
        const int i = now.indexOf(plannedIds.value(it.clip));
        if (i >= 0 && !used[i]) {
            used[i] = true;
            c.items.push_back({i, it.role, it.key});
        }
    }
    for (int s : planned.skipped) {
        const int i = now.indexOf(plannedIds.value(s));
        if (i >= 0 && !used[i]) {
            used[i] = true;
            c.skipped << i;
        }
    }
    // Clips the plan did not know go in before the end.
    for (int i = 0; i < now.size(); ++i)
        if (!used[i])
            c.items.insert(std::max<qsizetype>(0, c.items.size() - 1), {i, StoryRole::Detail, false});
    while (c.skipped.size() > storyMaxSkips(int(now.size())))
        c.items.insert(std::max<qsizetype>(0, c.items.size() - 1), {c.skipped.takeLast(), StoryRole::Detail, false});
    if (c.items.isEmpty())
        return c;
    c.why = planned.why;
    c.valid = true;
    return c;
}

StoryChoice parseStory(const QString& answer, int count)
{
    StoryChoice c;
    const QJsonObject o = QJsonDocument::fromJson(answer.trimmed().toUtf8()).object();
    const QJsonArray story = o.value(QLatin1String("story")).toArray();
    if (count <= 0 || story.isEmpty())
        return c;
    QVector<bool> seen(count, false);
    QVector<StoryChoice::Item> items;
    QVector<int> skipped;
    for (const QJsonValue& v : story) {
        const QJsonArray pair = v.toArray();
        const int clip = pair.at(0).toInt() - 1;
        if (pair.size() != 2 || clip < 0 || clip >= count || seen[clip])
            continue;
        seen[clip] = true;
        const QString role = pair.at(1).toString();
        if (role == QLatin1String("skip")) {
            skipped << clip;
            continue;
        }
        const int r = storyRoleWords().indexOf(role);
        items.push_back({clip, r < 0 ? StoryRole::Action : StoryRole(r), false});
    }
    // Forgotten clips go in before the last one (a few at most).
    QVector<int> missing;
    for (int i = 0; i < count; ++i)
        if (!seen[i])
            missing << i;
    if (missing.size() * 4 > count || items.isEmpty())
        return c;
    for (int m : missing)
        items.insert(std::max<qsizetype>(0, items.size() - 1), {m, StoryRole::Detail, false});
    // Too many left out: the last ones skipped are kept after all.
    while (skipped.size() > storyMaxSkips(count))
        items.insert(std::max<qsizetype>(0, items.size() - 1), {skipped.takeLast(), StoryRole::Detail, false});
    // The opening comes first and the ending last, as the roles say.
    auto moveTo = [&](StoryRole role, bool first) {
        for (qsizetype i = first ? 0 : items.size() - 1; i >= 0 && i < items.size(); i += first ? 1 : -1)
            if (items[i].role == role) {
                const StoryChoice::Item it = items.takeAt(i);
                first ? items.prepend(it) : items.append(it);
                return;
            }
    };
    moveTo(StoryRole::Establishing, true);
    moveTo(StoryRole::Ending, false);
    int keys = 0;
    for (const QJsonValue& v : o.value(QLatin1String("key")).toArray())
        for (StoryChoice::Item& it : items)
            if (it.clip == v.toInt() - 1 && !it.key && keys < 3) {
                it.key = true;
                ++keys;
            }
    c.why = o.value(QLatin1String("why")).toString().trimmed();
    while (!c.why.isEmpty() && !c.why.front().isLetterOrNumber())
        c.why.remove(0, 1);
    c.items = items;
    c.skipped = skipped;
    c.valid = true;
    return c;
}

} // namespace mf
