#include "SmartClips.h"

#include <QSet>

#include <algorithm>
#include <cmath>

namespace mf {

double similarity(const QVector<float>& a, const QVector<float>& b)
{
    if (a.isEmpty() || a.size() != b.size())
        return 0;
    double d = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        d += double(a[i]) * b[i];
    return d;
}

void applyWish(ClipAnalysis& a, const QVector<QVector<float>>& wish, const QVector<QVector<float>>& neutral)
{
    a.relevance.clear();
    if (wish.isEmpty() || a.frameEmbeddings.isEmpty() || a.samples.isEmpty())
        return;
    // CLIP compares like its training: softmax over [wish..., neutral...] with
    // its logit scale (100); relevance = share of the wish prompts.
    QVector<double> rel;
    for (const QVector<float>& f : a.frameEmbeddings) {
        double w = 0, all = 0, top = -1e9;
        QVector<double> logits;
        for (const QVector<float>& t : wish)
            logits << 100.0 * similarity(f, t);
        for (const QVector<float>& t : neutral)
            logits << 100.0 * similarity(f, t);
        for (double l : logits)
            top = std::max(top, l);
        for (int i = 0; i < logits.size(); ++i) {
            const double e = std::exp(logits[i] - top);
            all += e;
            if (i < wish.size())
                w += e;
        }
        rel << (all > 0 ? w / all : 0.0);
    }
    double best = 0;
    a.relevance.resize(a.samples.size());
    for (int i = 0; i < a.samples.size(); ++i) {
        int k = 0;
        for (int j = 1; j < a.frameTimes.size(); ++j)
            if (std::abs(a.frameTimes[j] - a.samples[i].time) < std::abs(a.frameTimes[k] - a.samples[i].time))
                k = j;
        a.relevance[i] = float(rel.value(k));
        best = std::max(best, rel.value(k));
    }
    a.quality = 0.5 * a.quality + 0.5 * best; // clips that show the wish come first
}

SmartOrderResult smartOrder(const QStringList& ids, const QHash<QString, ClipAnalysis>& analysis,
                            const SmartOrderOptions& o)
{
    SmartOrderResult r;
    auto quality = [&](const QString& id) {
        const auto it = analysis.constFind(id);
        return it != analysis.constEnd() && it->valid ? it->quality : 0.5;
    };
    auto embedding = [&](const QString& id) {
        const auto it = analysis.constFind(id);
        return it != analysis.constEnd() ? it->embedding : QVector<float>();
    };
    // 1. The same clip twice, and near-duplicates (keep the better one).
    QStringList keep;
    QSet<QString> seen;
    for (const QString& id : ids) {
        if (seen.contains(id)) {
            if (o.skipDuplicates) {
                r.skipped << id;
                r.reasons << QStringLiteral("used twice");
                continue;
            }
        }
        seen.insert(id);
        keep << id;
    }
    if (o.skipDuplicates) {
        QStringList unique;
        for (const QString& id : keep) {
            int dup = -1;
            for (int j = 0; j < unique.size() && dup < 0; ++j)
                if (similarity(embedding(id), embedding(unique[j])) >= 0.95)
                    dup = j;
            if (dup < 0) {
                unique << id;
            } else if (quality(id) > quality(unique[dup])) {
                r.skipped << unique[dup];
                r.reasons << QStringLiteral("almost the same as another clip");
                unique[dup] = id;
            } else {
                r.skipped << id;
                r.reasons << QStringLiteral("almost the same as another clip");
            }
        }
        keep = unique;
    }
    // 2. Clearly bad clips, while enough good ones remain (worst first).
    if (o.skipBad) {
        QStringList byQuality = keep;
        std::stable_sort(byQuality.begin(), byQuality.end(), [&](const QString& a, const QString& b) { return quality(a) < quality(b); });
        for (const QString& id : byQuality) {
            if (keep.size() <= o.keepAtLeast || quality(id) >= 0.3)
                break;
            keep.removeOne(id);
            r.skipped << id;
            r.reasons << QStringLiteral("blurry, dark or shaky");
        }
    }
    if (!o.reorder) {
        r.ids = keep;
        return r;
    }
    if (keep.size() < 3) { // just the better one first
        std::stable_sort(keep.begin(), keep.end(), [&](const QString& a, const QString& b) { return quality(a) > quality(b); });
        r.ids = keep;
        return r;
    }
    // 3. Best first, second best last, the rest: each next shot close to the
    // previous one (similar shots together); without descriptions, by quality.
    QStringList rest = keep;
    std::stable_sort(rest.begin(), rest.end(), [&](const QString& a, const QString& b) { return quality(a) > quality(b); });
    const QString first = rest.takeFirst();
    const QString last = rest.takeFirst();
    QStringList order{first};
    while (!rest.isEmpty()) {
        int best = 0;
        double bestValue = -1e9;
        for (int i = 0; i < rest.size(); ++i) {
            const double v = 0.7 * similarity(embedding(order.last()), embedding(rest[i])) + 0.3 * quality(rest[i]);
            if (v > bestValue) {
                bestValue = v;
                best = i;
            }
        }
        order << rest.takeAt(best);
    }
    order << last;
    r.ids = order;
    return r;
}

} // namespace mf
