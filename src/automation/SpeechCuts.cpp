#include "SpeechCuts.h"

#include "ClipAnalysis.h"

#include <QJsonObject>
#include <QRegularExpression>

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
    return endsSentence(t) || (!t.isEmpty() && QStringLiteral(",;:").contains(t.back()));
}
} // namespace

SpeechWords wordsFromSegments(const QVector<SubtitleSegment>& segments)
{
    static const QRegularExpression noise(QStringLiteral(R"(^\s*[\[\(\*♪].*[\]\)\*♪]?\s*$)"));
    SpeechWords out;
    for (const SubtitleSegment& s : segments) {
        const QString text = s.text.trimmed();
        if (text.isEmpty() || noise.match(text).hasMatch() || s.end <= s.start)
            continue;
        // Pieces of one word (no space before them) join the previous word.
        if (!out.isEmpty() && !s.text.startsWith(QLatin1Char(' ')) && s.start - out.last().end < kFlicksPerSecond / 20 &&
            !text.front().isUpper()) {
            out.last().text += text;
            out.last().end = std::max(out.last().end, s.end);
            continue;
        }
        out.push_back({s.start, s.end, text});
    }
    std::stable_sort(out.begin(), out.end(), [](const SpokenWord& a, const SpokenWord& b) { return a.start < b.start; });
    return out;
}

QVector<std::pair<Flicks, Flicks>> quietParts(const std::vector<float>& samples, Flicks minLength)
{
    QVector<std::pair<Flicks, Flicks>> out;
    constexpr int kFrame = 320; // 20 ms at 16 kHz
    const size_t frames = samples.size() / kFrame;
    if (frames < 5)
        return out;
    std::vector<float> rms(frames);
    for (size_t f = 0; f < frames; ++f) {
        double sum = 0;
        for (int i = 0; i < kFrame; ++i) {
            const double v = samples[f * kFrame + i];
            sum += v * v;
        }
        rms[f] = float(std::sqrt(sum / kFrame));
    }
    std::vector<float> sorted = rms;
    std::sort(sorted.begin(), sorted.end());
    const float floor = sorted[sorted.size() / 10], loud = sorted[sorted.size() * 9 / 10];
    if (loud < 1e-4f)
        return out; // silence
    const float threshold = floor + 0.12f * (loud - floor);
    const Flicks frameLen = kFlicksPerSecond / 50;
    size_t runStart = 0;
    bool inQuiet = false;
    for (size_t f = 0; f <= frames; ++f) {
        const bool quiet = f < frames && rms[f] < threshold;
        if (quiet && !inQuiet) {
            runStart = f;
            inQuiet = true;
        } else if (!quiet && inQuiet) {
            inQuiet = false;
            const Flicks a = Flicks(runStart) * frameLen, b = Flicks(f) * frameLen;
            if (b - a >= minLength)
                out.push_back({a, b});
        }
    }
    return out;
}

void alignWordsToPauses(SpeechWords& words, const QVector<std::pair<Flicks, Flicks>>& quiet)
{
    if (words.isEmpty() || quiet.isEmpty())
        return;
    // Pieces: sentences, and phrases ending in a comma.
    QVector<std::pair<int, int>> pieces; // [first, last] word index
    int first = 0;
    for (int i = 0; i < words.size(); ++i)
        if (endsPhrase(words[i].text) || i + 1 == words.size()) {
            pieces.push_back({first, i});
            first = i + 1;
        }
    const Flicks reach = kFlicksPerSecond * 45 / 100;
    QVector<Flicks> startOf(pieces.size()), endOf(pieces.size());
    for (int k = 0; k < pieces.size(); ++k) {
        startOf[k] = words[pieces[k].first].start;
        endOf[k] = words[pieces[k].second].end;
    }
    QVector<bool> used(quiet.size(), false);
    // The best pause for a boundary: long (up to 0.3 s counts) and near.
    auto bestPause = [&](Flicks guess, Flicks after) {
        int best = -1;
        double bestScore = -1e9;
        for (int q = 0; q < quiet.size(); ++q) {
            if (used[q] || quiet[q].first < after || quiet[q].second < guess - reach || quiet[q].first > guess + reach)
                continue;
            const double len = time::toSeconds(quiet[q].second - quiet[q].first);
            const double dist = std::abs(time::toSeconds((quiet[q].first + quiet[q].second) / 2 - guess));
            const double score = std::min(len, 0.3) - 0.5 * dist;
            if (score > bestScore) {
                bestScore = score;
                best = q;
            }
        }
        return best;
    };
    Flicks floorTime = 0;
    for (int k = 0; k + 1 < pieces.size(); ++k) {
        const Flicks guess = (endOf[k] + startOf[k + 1]) / 2;
        const int q = bestPause(guess, floorTime);
        if (q < 0 || quiet[q].first <= startOf[k] || quiet[q].second >= endOf[k + 1])
            continue; // no pause there (or it would swallow a piece): Whisper's times stay
        used[q] = true;
        endOf[k] = quiet[q].first;
        startOf[k + 1] = quiet[q].second;
        floorTime = quiet[q].second;
    }
    // Before the first and after the last piece.
    for (int q = 0; q < quiet.size(); ++q) {
        if (used[q])
            continue;
        if (quiet[q].first <= startOf.first() && quiet[q].second > startOf.first() - reach &&
            quiet[q].second < startOf.first() + reach && quiet[q].second < endOf.first())
            startOf.first() = quiet[q].second;
        if (quiet[q].second >= endOf.last() && quiet[q].first < endOf.last() + reach && quiet[q].first > endOf.last() - reach &&
            quiet[q].first > startOf.last())
            endOf.last() = quiet[q].first;
    }
    // Fit each piece's words into [startOf, endOf].
    for (int k = 0; k < pieces.size(); ++k) {
        const auto [a, b] = pieces[k];
        const Flicks from = words[a].start, to = words[b].end;
        if (to <= from || endOf[k] <= startOf[k])
            continue;
        const double scale = double(endOf[k] - startOf[k]) / double(to - from);
        for (int i = a; i <= b; ++i) {
            words[i].start = startOf[k] + Flicks(double(words[i].start - from) * scale);
            words[i].end = startOf[k] + Flicks(double(words[i].end - from) * scale);
        }
    }
}

QJsonArray speechToJson(const SpeechWords& words)
{
    QJsonArray a;
    for (const SpokenWord& w : words)
        a.append(QJsonArray{QString::number(w.start), QString::number(w.end), w.text});
    return a;
}

SpeechWords speechFromJson(const QJsonArray& a)
{
    SpeechWords out;
    for (const QJsonValue& v : a) {
        const QJsonArray w = v.toArray();
        if (w.size() == 3)
            out.push_back({w.at(0).toString().toLongLong(), w.at(1).toString().toLongLong(), w.at(2).toString()});
    }
    return out;
}

double cutPenalty(const SpeechWords& words, Flicks t, Flicks margin)
{
    if (words.isEmpty())
        return 0;
    // First word ending after t - margin.
    const auto it = std::lower_bound(words.begin(), words.end(), t - margin,
                                     [](const SpokenWord& w, Flicks v) { return w.end < v; });
    if (it != words.end() && it->start - margin <= t) {
        // Touches a word: 0.5 at its safety edge, 1 in its middle.
        const double half = double(it->end - it->start) / 2 + double(margin);
        const double mid = double(it->start + it->end) / 2;
        const double depth = std::clamp(1.0 - std::abs(double(t) - mid) / std::max(1.0, half), 0.0, 1.0);
        return 0.5 + 0.5 * depth;
    }
    // In a gap: before all speech, after all speech, or between two words.
    if (it == words.begin() || it == words.end())
        return 0;
    const SpokenWord& before = *(it - 1);
    const SpokenWord& after = *it;
    const Flicks gap = after.start - before.end;
    if (endsSentence(before.text) || gap >= kFlicksPerSecond / 2)
        return 0;                 // end of a sentence or a real pause
    if (endsPhrase(before.text) || gap >= kFlicksPerSecond / 4)
        return 0.15;              // a comma or a short breath
    return 0.45;                  // between two words of one sentence
}

SpeechWindow speechAwareStart(const SpeechWords& words, const ClipAnalysis* analysis, Flicks preferred, Flicks length,
                              Flicks avail, Flicks range)
{
    const Flicks maxStart = std::max<Flicks>(0, avail - length);
    SpeechWindow best{std::clamp<Flicks>(preferred, 0, maxStart), 1e9};
    if (words.isEmpty()) {
        best.penalty = 0;
        return best;
    }
    const bool quality = analysis && analysis->valid && !analysis->samples.isEmpty();
    const Flicks step = kFlicksPerSecond / 20;
    double bestCost = 1e9;
    for (Flicks s = std::max<Flicks>(0, preferred - range); s <= std::min(maxStart, preferred + range); s += step) {
        const double pen = cutPenalty(words, s) + cutPenalty(words, s + length);
        // Keep speech: the share of the part filled by whole words.
        Flicks spoken = 0;
        for (const SpokenWord& w : words)
            if (w.start >= s && w.end <= s + length)
                spoken += w.end - w.start;
        double cost = pen + 0.1 * std::abs(double(s - preferred)) / double(std::max<Flicks>(1, range)) -
                      0.35 * std::min(1.0, double(spoken) / double(std::max<Flicks>(1, length)) * 1.5);
        if (quality)
            cost += 0.6 * (1.0 - analysis->scoreOf(s, length));
        if (cost < bestCost) {
            bestCost = cost;
            best = {s, pen};
        }
    }
    if (bestCost >= 1e9) // no room to move: the preferred start as it is
        best.penalty = cutPenalty(words, best.start) + cutPenalty(words, best.start + length);
    return best;
}

QVector<SubtitleSegment> captionLines(const SpeechWords& words, int maxChars, Flicks pause)
{
    QVector<SubtitleSegment> out;
    SubtitleSegment cur;
    auto flush = [&] {
        if (!cur.text.isEmpty())
            out.push_back(cur);
        cur = {};
    };
    for (int i = 0; i < words.size(); ++i) {
        const SpokenWord& w = words[i];
        if (!cur.text.isEmpty() &&
            (w.start - cur.end >= pause || cur.text.size() + 1 + w.text.size() > maxChars))
            flush();
        if (cur.text.isEmpty()) {
            cur.start = w.start;
            cur.text = w.text;
        } else {
            cur.text += QLatin1Char(' ') + w.text;
        }
        cur.end = w.end;
        if (endsSentence(w.text) || (endsPhrase(w.text) && cur.text.size() >= maxChars / 2))
            flush();
    }
    flush();
    // Readable: at least 0.8 s on screen where there is room, never overlapping.
    for (int i = 0; i < out.size(); ++i) {
        const Flicks limit = i + 1 < out.size() ? out[i + 1].start : out[i].end + kFlicksPerSecond;
        out[i].end = std::min(limit, std::max(out[i].end, out[i].start + kFlicksPerSecond * 8 / 10));
    }
    return out;
}

} // namespace mf
