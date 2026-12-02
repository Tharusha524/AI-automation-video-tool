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

// ================================================================ story
QString storyRoleName(StoryRole r)
{
    switch (r) {
    case StoryRole::Establishing: return QStringLiteral("Establishing");
    case StoryRole::Introduction: return QStringLiteral("Introduction");
    case StoryRole::Action: return QStringLiteral("Action");
    case StoryRole::Reaction: return QStringLiteral("Reaction");
    case StoryRole::Detail: return QStringLiteral("Detail");
    case StoryRole::Ending: return QStringLiteral("Ending");
    }
    return {};
}

const QVector<QStringList>& storyRolePrompts()
{
    static const QVector<QStringList> p = {
        {"a wide shot of a place", "an aerial view of a city or landscape", "a building exterior", "a wide view of a stadium or a venue"},
        {"a portrait of a person", "a person looking at the camera", "a group of people posing", "a product on a table"},
        {"people in action", "a person running or jumping", "sports action", "people dancing", "a person using a product"},
        {"people celebrating", "a smiling face close-up", "people cheering and clapping", "a happy crowd"},
        {"a close-up of an object", "a close-up of hands", "a close-up of food", "close-up details of clothing or a product"},
        {"a sunset", "a calm wide view at the end of the day", "people waving goodbye", "a final pose"},
    };
    return p;
}

QVector<StoryRole> storySequence(const QString& category)
{
    using R = StoryRole;
    const QString c = category.toLower();
    if (c.contains(QLatin1String("advert")) || c.contains(QLatin1String("product")) || c.contains(QLatin1String("social")))
        return {R::Establishing, R::Introduction, R::Detail, R::Action, R::Reaction, R::Ending};
    if (c.contains(QLatin1String("fashion")))
        return {R::Establishing, R::Introduction, R::Detail, R::Action, R::Ending, R::Reaction};
    if (c.contains(QLatin1String("sport")))
        return {R::Establishing, R::Introduction, R::Action, R::Reaction, R::Detail, R::Ending};
    return {R::Establishing, R::Introduction, R::Action, R::Reaction, R::Detail, R::Ending}; // events, travel, general
}

QStringList StoryPlan::ids() const
{
    QStringList out;
    for (const StoryClip& c : clips)
        out << c.id;
    return out;
}

QHash<QString, double> StoryPlan::weights() const
{
    QHash<QString, double> w;
    for (const StoryClip& c : clips)
        w.insert(c.id, c.importance);
    return w;
}

StoryPlan planStory(const QStringList& ids, const QHash<QString, ClipAnalysis>& analysis,
                    const QHash<QString, QVector<double>>& roleScores, const QString& category)
{
    StoryPlan plan;
    const QVector<StoryRole> seq = storySequence(category);
    struct Item {
        QString id;
        double score[kStoryRoles] = {};
        double quality = 0.5, activity = 0.3;
        int role = 2;
    };
    QVector<Item> items;
    for (const QString& id : ids) {
        Item it;
        it.id = id;
        const auto a = analysis.constFind(id);
        if (a != analysis.constEnd() && a->valid) {
            it.quality = a->quality;
            double act = 0;
            for (const MomentSample& s : a->samples)
                act += s.activity;
            it.activity = a->samples.isEmpty() ? 0.3 : act / a->samples.size();
        }
        const QVector<double> rs = roleScores.value(id);
        for (int r = 0; r < kStoryRoles; ++r)
            it.score[r] = r < rs.size() ? rs[r] : 1.0 / kStoryRoles;
        // Faces: big faces introduce people, smiles are reactions, no faces
        // suits places and details.
        if (a != analysis.constEnd() && a->facesDone) {
            double size = 0, smile = 0, withFaces = 0;
            for (const FrameFaces& f : a->faces)
                if (f.count > 0) {
                    size = std::max(size, std::sqrt(f.main.width() * f.main.height()));
                    smile = std::max(smile, double(f.smile));
                    withFaces += 1;
                }
            const double share = a->faces.isEmpty() ? 0 : withFaces / a->faces.size();
            it.score[int(StoryRole::Introduction)] += 0.3 * std::clamp(size * 3.0, 0.0, 1.0) * share;
            it.score[int(StoryRole::Reaction)] += 0.3 * smile * share;
            it.score[int(StoryRole::Establishing)] -= 0.1 * share;
        }
        // Motion: moving shots are action, still shots establish or show details.
        it.score[int(StoryRole::Action)] += 0.25 * (it.activity - 0.3);
        it.score[int(StoryRole::Establishing)] += 0.1 * (0.3 - it.activity);
        int best = 0;
        for (int r = 1; r < kStoryRoles; ++r)
            if (it.score[r] > it.score[best])
                best = r;
        it.role = best;
        items << it;
    }
    if (items.isEmpty())
        return plan;
    // The opening is the clip that establishes best; the closing the best
    // ending (when there are enough clips).
    auto takeBest = [&](StoryRole r) {
        int b = -1;
        for (int i = 0; i < items.size(); ++i)
            if (b < 0 || items[i].score[int(r)] + 0.1 * items[i].quality > items[b].score[int(r)] + 0.1 * items[b].quality)
                b = i;
        Item it = items.takeAt(b);
        it.role = int(r);
        return it;
    };
    QVector<Item> opening, closing;
    if (items.size() >= 3)
        opening << takeBest(StoryRole::Establishing);
    if (items.size() >= 3 && seq.contains(StoryRole::Ending))
        closing << takeBest(StoryRole::Ending);
    // The rest in the order of the roles; inside a role, better shots first.
    QVector<Item> middle;
    for (StoryRole r : seq) {
        QVector<Item> group;
        for (const Item& it : items)
            if (it.role == int(r))
                group << it;
        std::stable_sort(group.begin(), group.end(), [](const Item& a, const Item& b) { return a.quality > b.quality; });
        middle << group;
    }
    for (const QVector<Item>& part : {opening, middle, closing})
        for (const Item& it : part) {
            StoryClip c;
            c.id = it.id;
            c.role = StoryRole(it.role);
            // Importance: action and reactions stay longer, details are quick.
            const double roleFactor = c.role == StoryRole::Action || c.role == StoryRole::Reaction ? 1.25
                                      : c.role == StoryRole::Detail                                  ? 0.8
                                                                                                     : 1.0;
            c.importance = std::clamp(roleFactor * (0.85 + 0.3 * it.quality), 0.75, 1.5);
            plan.clips << c;
        }
    return plan;
}

double peopleScore(const FrameFaces& f)
{
    if (f.count <= 0)
        return 0;
    const double area = f.main.width() * f.main.height();
    return std::clamp(std::sqrt(area) * 4.0, 0.0, 1.0) * (0.6 + 0.4 * std::clamp(double(f.smile), 0.0, 1.0));
}

void applyPeople(ClipAnalysis& a)
{
    if (a.faces.isEmpty() || a.samples.isEmpty())
        return;
    if (a.relevance.size() != a.samples.size())
        a.relevance = QVector<float>(a.samples.size(), 0.0f);
    double best = 0;
    for (int i = 0; i < a.samples.size(); ++i) {
        const FrameFaces* f = a.facesAt(a.samples[i].time);
        const double p = f ? peopleScore(*f) : 0.0;
        a.relevance[i] = std::max(a.relevance[i], float(p));
        best = std::max(best, p);
    }
    a.quality = 0.7 * a.quality + 0.3 * best; // clips with people come first
}

// ================================================================ auto edit
const QVector<std::pair<QString, QStringList>>& autoStylePrompts()
{
    static const QVector<std::pair<QString, QStringList>> p = {
        {QStringLiteral("event"),
         {"people at a party", "a wedding", "a birthday celebration", "a concert or a festival", "a group of friends",
          "a family gathering", "a beautiful landscape on a trip", "people playing sports"}},
        {QStringLiteral("product"),
         {"a product on a table", "a close-up of a product", "food on a plate", "clothes and fashion",
          "a shop or a store", "an advertisement photo"}},
    };
    return p;
}

AutoStyleChoice chooseAutoStyle(const QVector<QHash<QString, double>>& perClip, int verticalClips, int totalClips,
                                int format)
{
    AutoStyleChoice c;
    const bool vertical = format == 2 || (format == 0 && totalClips > 0 && verticalClips * 2 > totalClips);
    if (vertical) {
        c.templateId = QStringLiteral("social-ad");
        c.why = format == 2 ? QStringLiteral("vertical video") : QStringLiteral("most clips are vertical");
        return c;
    }
    double event = 0, product = 0;
    for (const QHash<QString, double>& s : perClip) {
        event += s.value(QStringLiteral("event"));
        product += s.value(QStringLiteral("product"));
    }
    if (perClip.isEmpty() || event + product <= 0) {
        c.templateId = QStringLiteral("event-slideshow");
        c.why = QStringLiteral("general style (the clips' content was not analysed)");
    } else if (product > event) {
        c.templateId = QStringLiteral("product-ad");
        c.why = QStringLiteral("the clips show products / food");
    } else {
        c.templateId = QStringLiteral("event-slideshow");
        c.why = QStringLiteral("the clips show people / places / an event");
    }
    return c;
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
