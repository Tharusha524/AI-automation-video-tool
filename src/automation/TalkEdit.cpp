#include "TalkEdit.h"

#include "Reframe.h"

#include "LayerContent.h"
#include "Project.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cmath>

namespace mf {

namespace {

bool endsSentence(const QString& w)
{
    const QString t = w.trimmed();
    return !t.isEmpty() && QStringLiteral(".!?…।").contains(t.back());
}
bool endsPhrase(const QString& w)
{
    const QString t = w.trimmed();
    return !t.isEmpty() && QStringLiteral(",;:").contains(t.back());
}
QString plain(const QString& w)
{
    QString s = w.toLower();
    s.remove(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}']")));
    return s;
}

const QSet<QString>& fillerWords()
{
    static const QSet<QString> s{
        "okay", "ok", "um", "umm", "uh", "uhh", "hmm", "mm", "mhm", "yeah", "yes", "yep", "so", "right", "well",
        "alright", "hi", "hello", "hey", "oh", "ah", "like", "and", "but", "you", "know", "i", "mean", "just",
        "let's", "lets", "go", "thanks", "thank", "bye", "wow", "cool", "nice", "good", "fine", "no", "huh",
        "anyway", "actually", "basically"};
    return s;
}
const QSet<QString>& stopWords()
{
    static const QSet<QString> s{
        "this", "that", "with", "have", "from", "they", "them", "then", "than", "there", "their", "what", "when",
        "where", "which", "will", "would", "could", "should", "been", "were", "your", "yours", "about", "just",
        "like", "really", "very", "also", "into", "some", "more", "much", "okay", "yeah", "well", "know", "here",
        "it's", "that's", "i'm", "you're", "we're", "don't", "didn't", "because", "going", "gonna", "want",
        "thing", "things", "something", "actually", "basically", "right", "alright", "hello", "thanks"};
    return s;
}

struct Range {
    int first = 0, last = 0; // word indexes
};

// Sentences as word ranges; very long ones split at commas.
QVector<Range> sentenceRanges(const SpeechWords& words)
{
    QVector<Range> out;
    const Flicks longSentence = 12 * kFlicksPerSecond, minPiece = 4 * kFlicksPerSecond;
    int first = 0;
    for (int i = 0; i < words.size(); ++i) {
        const bool last = i + 1 == words.size();
        const bool end = endsSentence(words[i].text);
        const bool longEnough = words[i].end - words[first].start >= minPiece;
        const bool pause = i + 1 < words.size() && words[i + 1].start - words[i].end >= kFlicksPerSecond / 20;
        const bool tooLong = endsPhrase(words[i].text) && pause && longEnough &&
                             [&] { // the whole sentence is long
                                 int j = i;
                                 while (j + 1 < words.size() && !endsSentence(words[j].text))
                                     ++j;
                                 return words[j].end - words[first].start > longSentence;
                             }();
        if (end || last || tooLong) {
            out.push_back({first, i});
            first = i + 1;
        }
    }
    return out;
}

} // namespace

bool isTalkingClip(const SpeechWords& words, Flicks duration)
{
    if (duration < 10 * kFlicksPerSecond || words.size() < 15)
        return false;
    Flicks spoken = 0;
    for (const SpokenWord& w : words)
        spoken += std::max<Flicks>(0, w.end - w.start);
    return double(spoken) >= 0.35 * double(duration);
}

QVector<TalkSentence> talkSentences(const SpeechWords& words, const ClipAnalysis* analysis)
{
    QVector<TalkSentence> out;
    const QVector<Range> ranges = sentenceRanges(words);
    const bool picture = analysis && analysis->valid && !analysis->samples.isEmpty();
    QString previous;
    for (const Range& r : ranges) {
        TalkSentence s;
        s.start = words[r.first].start;
        s.end = words[r.last].end;
        QStringList parts, norm;
        int content = 0;
        bool onlyFiller = true;
        for (int i = r.first; i <= r.last; ++i) {
            parts << words[i].text.trimmed();
            const QString p = plain(words[i].text);
            if (p.isEmpty())
                continue;
            norm << p;
            if (!fillerWords().contains(p))
                onlyFiller = false;
            if (p.size() >= 4 && !stopWords().contains(p))
                ++content;
        }
        s.text = parts.join(QLatin1Char(' '));
        s.words = norm.size();
        s.filler = onlyFiller;
        const QString key = norm.join(QLatin1Char(' '));
        s.repeat = !key.isEmpty() && key == previous;
        if (!key.isEmpty())
            previous = key;
        // How much it says: content words, a little more for questions and
        // for full sentences, less for tiny ones; a sharp picture helps.
        double score = std::min(1.0, content / 8.0) * 0.6;
        if (s.text.endsWith(QLatin1Char('?')))
            score += 0.1;
        if (s.words < 4)
            score -= 0.2;
        if (picture)
            score += 0.2 * analysis->scoreOf(s.start, std::max<Flicks>(kFlicksPerSecond / 4, s.end - s.start));
        s.score = score;
        out.push_back(s);
    }
    // The opening and the ending carry the story: keep them when they say something.
    for (int i = 0; i < out.size(); ++i)
        if (!out[i].filler && !out[i].repeat && out[i].words >= 4) {
            out[i].score += 0.5;
            break;
        }
    for (int i = out.size() - 1; i >= 0; --i)
        if (!out[i].filler && !out[i].repeat && out[i].words >= 4) {
            out[i].score += 0.4;
            break;
        }
    return out;
}

bool talkTextMatches(const QString& sentence, const QString& asked)
{
    auto norm = [](const QString& t) {
        QStringList w;
        for (const QString& x : t.toLower().split(QRegularExpression(QStringLiteral(R"(\s+)")), Qt::SkipEmptyParts))
            if (const QString p = plain(x); !p.isEmpty())
                w << p;
        return w;
    };
    const QStringList s = norm(sentence), a = norm(asked);
    if (s.isEmpty() || a.isEmpty())
        return false;
    const QString ss = QLatin1Char(' ') + s.join(QLatin1Char(' ')) + QLatin1Char(' ');
    const QString aa = QLatin1Char(' ') + a.join(QLatin1Char(' ')) + QLatin1Char(' ');
    if (ss.contains(aa))
        return true;                       // "the gym" is in the sentence
    return s.size() >= 2 && aa.contains(ss); // the sentence is part of the picked text
}

TalkPlan planTalk(const SpeechWords& words, Flicks clipDuration, Flicks target, const ClipAnalysis* analysis,
                  const QStringList& dropAsked, const QStringList& keepAsked, const QVector<int>& meaning)
{
    TalkPlan plan;
    QVector<TalkSentence> sentences = talkSentences(words, analysis);
    const bool ai = meaning.size() == sentences.size();
    if (ai) // the AI's understanding counts most; the counted words break ties
        for (int i = 0; i < sentences.size(); ++i)
            sentences[i].score += 0.25 * meaning[i];
    plan.sentences = sentences.size();
    if (sentences.isEmpty())
        return plan;
    // Each sentence with a little air: a breath before, the end of the last
    // word after, never more than half the pause to its neighbours.
    const Flicks before = kFlicksPerSecond * 12 / 100, after = kFlicksPerSecond / 4;
    QVector<Flicks> from(sentences.size()), to(sentences.size());
    for (int i = 0; i < sentences.size(); ++i) {
        const Flicks prevEnd = i > 0 ? sentences[i - 1].end : 0;
        const Flicks nextStart = i + 1 < sentences.size() ? sentences[i + 1].start : (clipDuration > 0 ? clipDuration : sentences[i].end + after);
        from[i] = std::max(sentences[i].start - before, i > 0 ? (prevEnd + sentences[i].start) / 2 : Flicks(0));
        to[i] = std::min(sentences[i].end + after, i + 1 < sentences.size() ? (sentences[i].end + nextStart) / 2 : nextStart);
        from[i] = std::max<Flicks>(0, from[i]);
        if (clipDuration > 0)
            to[i] = std::min(to[i], clipDuration);
        to[i] = std::max(to[i], from[i]);
    }
    QVector<bool> keep(sentences.size(), false);
    QVector<int> candidates;
    auto matchesAny = [](const QString& text, const QStringList& list) {
        return std::any_of(list.begin(), list.end(), [&](const QString& a) { return talkTextMatches(text, a); });
    };
    QVector<bool> wanted(sentences.size(), false);
    for (int i = 0; i < sentences.size(); ++i) {
        if (matchesAny(sentences[i].text, dropAsked)) {
            ++plan.asked;
            continue;
        }
        wanted[i] = matchesAny(sentences[i].text, keepAsked);
        if (wanted[i])
            candidates.push_back(i);
        else if (sentences[i].filler)
            ++plan.fillers;
        else if (sentences[i].repeat)
            ++plan.repeats;
        else if (ai && meaning[i] <= 1 && sentences.size() > 1)
            ++plan.unclear;
        else
            candidates.push_back(i);
    }
    if (target <= 0) {
        for (int i : candidates)
            keep[i] = true;
    } else {
        std::stable_sort(candidates.begin(), candidates.end(), [&](int a, int b) {
            return (sentences[a].score + (wanted[a] ? 10 : 0)) > (sentences[b].score + (wanted[b] ? 10 : 0));
        });
        Flicks total = 0;
        const Flicks limit = target + target / 10;
        for (int i : candidates) {
            const Flicks len = to[i] - from[i];
            if (total + len > limit)
                continue;
            // A cut-down talk: tiny bits ("I'm good.") on their own make jumpy cuts.
            if (sentences[i].words < 3 && candidates.size() > 3 && !wanted[i])
                continue;
            keep[i] = true;
            total += len;
        }
        if (total == 0 && !candidates.isEmpty())
            keep[candidates.first()] = true; // too long for the target: the best sentence alone
    }
    // In the original order; neighbours that follow each other closely stay
    // one piece (no cut), longer pauses between them are cut out.
    const Flicks join = kFlicksPerSecond * 8 / 10;
    for (int i = 0; i < sentences.size(); ++i) {
        if (!keep[i])
            continue;
        ++plan.kept;
        const bool follows = i > 0 && keep[i - 1] && sentences[i].start - sentences[i - 1].end <= join;
        if (follows && !plan.segments.isEmpty()) {
            plan.segments.last().to = to[i];
            plan.segments.last().text += QLatin1Char(' ') + sentences[i].text;
        } else {
            plan.segments.push_back({from[i], to[i], sentences[i].text});
        }
    }
    for (const TalkSegment& s : plan.segments)
        plan.length += s.to - s.from;
    return plan;
}

// ---- the timeline

namespace {

Flicks snapTo(Flicks t, Flicks frame) { return Flicks(std::llround(double(t) / double(frame))) * frame; }

double coverScale(const MediaItem* m, QSize canvas)
{
    const QSizeF native = m && m->info.width > 0 ? QSizeF(m->info.width, m->info.height) : QSizeF(canvas);
    const QSizeF fit = native.scaled(QSizeF(canvas), Qt::KeepAspectRatio);
    return 100.0 * std::max(canvas.width() / fit.width(), canvas.height() / fit.height());
}

void setScale(Clip& c, double s)
{
    c.props[prop::ScaleX].value = s;
    c.props[prop::ScaleY].value = s;
}

Track makeTrack(TrackType type, const QString& name)
{
    Track t;
    t.id = Timeline::newId();
    t.type = type;
    t.name = name;
    return t;
}

} // namespace

TalkResult buildTalkTracks(const TalkInput& in, const Project& project)
{
    TalkResult r;
    const Flicks frame = in.fps.num > 0 ? kFlicksPerSecond * in.fps.den / in.fps.num : kFlicksPerSecond / 30;
    Track v1 = makeTrack(TrackType::Video, QStringLiteral("V1")), v2 = makeTrack(TrackType::Video, QStringLiteral("V2")),
          v3 = makeTrack(TrackType::Video, QStringLiteral("V3"));
    Track a1 = makeTrack(TrackType::Audio, QStringLiteral("A1")), a2 = makeTrack(TrackType::Audio, QStringLiteral("A2"));
    // A picture bigger than the canvas (e.g. landscape in a vertical video) follows the person.
    auto follow = [&](Clip& c, const MediaItem* m) {
        const auto an = in.analyses.constFind(m->id);
        if (an != in.analyses.constEnd() && m->info.width > 0)
            followFace(c, *an, QSizeF(m->info.width, m->info.height), QSizeF(in.canvas), c.props.value(prop::ScaleX).value);
    };

    // ---- the talk: its sentences back to back
    Flicks t = 0;
    for (const auto& [mediaId, plan] : in.talks) {
        const MediaItem* m = project.findMedia(mediaId);
        if (!m)
            continue;
        const double base = coverScale(m, in.canvas);
        bool punch = false;
        Flicks lastTo = -1;
        for (const TalkSegment& s : plan.segments) {
            const Flicks dur = snapTo(s.to - s.from, frame);
            if (dur <= 0)
                continue;
            // A jump cut inside one shot: alternate a slight zoom so the cut reads as intended.
            if (lastTo >= 0 && s.from > lastTo + frame)
                punch = !punch;
            lastTo = s.to;
            Clip c;
            c.id = Timeline::newId();
            c.mediaId = mediaId;
            c.start = t;
            c.duration = dur;
            c.sourceIn = std::max<Flicks>(0, snapTo(s.from, frame));
            setScale(c, base * (punch ? 1.1 : 1.0));
            follow(c, m);
            if (m->info.hasAudio) {
                Clip a;
                a.id = Timeline::newId();
                a.mediaId = mediaId;
                a.start = c.start;
                a.duration = c.duration;
                a.sourceIn = c.sourceIn;
                a.linkId = Timeline::newId();
                c.linkId = a.linkId;
                const double fade = std::min(0.06, time::toSeconds(dur) / 4);
                a.props[prop::FadeIn].value = fade;
                a.props[prop::FadeOut].value = fade;
                a2.clips.push_back(a);
            }
            r.clipText.insert(c.id, s.text);
            v1.clips.push_back(c);
            t += dur;
        }
    }
    r.duration = t;
    if (t <= 0)
        return r;

    // ---- cut-aways: other clips over the talk (the voice goes on), spread out
    const Flicks edge = 4 * kFlicksPerSecond, each = kFlicksPerSecond * 5 / 2, gapMin = 6 * kFlicksPerSecond;
    const Flicks span = t - 2 * edge;
    const int room = span > each ? int(span / gapMin) + 1 : 0;
    const int n = std::min<int>(int(in.cutaways.size()), room);
    for (int i = 0; i < n; ++i) {
        const MediaItem* m = project.findMedia(in.cutaways[i]);
        if (!m)
            continue;
        Clip c;
        c.id = Timeline::newId();
        c.mediaId = m->id;
        const Flicks centre = edge + Flicks(double(span) * (i + 0.5) / n);
        c.start = snapTo(std::clamp<Flicks>(centre - each / 2, edge, t - edge - each), frame);
        c.duration = snapTo(each, frame);
        if (m->type == MediaType::Video) {
            const Flicks avail = m->info.duration;
            const auto an = in.analyses.constFind(m->id);
            c.sourceIn = an != in.analyses.constEnd() && an->valid ? an->bestStart(c.duration) : avail / 10;
            c.sourceIn = std::clamp<Flicks>(c.sourceIn, 0, std::max<Flicks>(0, avail - c.duration));
        }
        setScale(c, coverScale(m, in.canvas));
        follow(c, m);
        LayerLook look;
        look.in.type = look.out.type = QStringLiteral("dissolve");
        look.in.duration = look.out.duration = snapTo(kFlicksPerSecond * 3 / 10, frame);
        c.look = look.toJson();
        v2.clips.push_back(c);
    }

    // ---- title near the top for the first seconds
    if (!in.title.trimmed().isEmpty()) {
        TextStyle ts;
        ts.text = in.title.trimmed();
        ts.size = std::max(24.0, std::min(in.canvas.width(), in.canvas.height()) * 0.075);
        ts.weight = 800;
        ts.fill = 0xFFFFFFFF;
        ts.stroke = 0xFF000000;
        ts.strokeWidth = ts.size * 0.06;
        ts.in.type = TextAnimation::Type::Pop;
        ts.in.unit = TextAnimation::Unit::Word;
        ts.in.duration = 0.4;
        ts.out.type = TextAnimation::Type::Fade;
        ts.out.unit = TextAnimation::Unit::Line;
        ts.out.duration = 0.3;
        Clip c;
        c.id = Timeline::newId();
        c.kind = ClipKind::Text;
        c.content = ts.toJson();
        c.start = 0;
        c.duration = snapTo(std::min<Flicks>(t, 3 * kFlicksPerSecond), frame);
        c.props[prop::PosY].value = -in.canvas.height() * 0.33;
        v3.clips.push_back(c);
    }

    // ---- music under the talk (it is turned down under the voice afterwards)
    if (const MediaItem* m = project.findMedia(in.musicId); m && m->info.hasAudio) {
        Clip music;
        music.id = Timeline::newId();
        music.mediaId = m->id;
        music.start = 0;
        music.duration = m->info.duration > 0 ? std::min(t, m->info.duration) : t;
        music.props[prop::FadeOut].value = std::min(2.0, time::toSeconds(music.duration) / 4.0);
        a1.clips.push_back(music);
    }

    r.tracks << v1;
    if (!v2.clips.isEmpty())
        r.tracks << v2;
    if (!v3.clips.isEmpty())
        r.tracks << v3;
    r.tracks << a1 << a2;
    return r;
}

} // namespace mf
