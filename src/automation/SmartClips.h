#pragma once
// Smart clip choice for automatic videos.
//
// With the analysis of each clip (ClipAnalysis: picture quality, and
// optionally a CLIP description of what it shows), smartOrder() arranges a
// list of clips: the best shot first, a strong shot last, similar shots next
// to each other, and it leaves out near-duplicates and clearly bad clips
// (blurry / dark / shaky) when there are enough good ones.

#include "ClipAnalysis.h"

#include <QHash>
#include <QStringList>

namespace mf {

struct SmartOrderOptions {
    bool reorder = true;          // best first, similar together, strong ending
    bool skipDuplicates = true;   // near-identical clips (needs CLIP descriptions)
    bool skipBad = true;          // clearly bad clips, if at least `keepAtLeast` remain
    int keepAtLeast = 3;
};

struct SmartOrderResult {
    QStringList ids;              // the order to use
    QStringList skipped;          // left out (duplicates / bad)
    QStringList reasons;          // one line per skipped clip
};

// Cosine similarity of two unit-length descriptions (0 if either is missing).
double similarity(const QVector<float>& a, const QVector<float>& b);

// "Look for": how well each sample of a clip matches the wish (CLIP text
// embeddings of the wish and of neutral descriptions). Fills a.relevance
// (frames between described ones take the nearest one) and raises the clip's
// quality for ordering when the wish is clearly present.
void applyWish(ClipAnalysis& a, const QVector<QVector<float>>& wish, const QVector<QVector<float>>& neutral);

SmartOrderResult smartOrder(const QStringList& ids, const QHash<QString, ClipAnalysis>& analysis,
                            const SmartOrderOptions& options = {});

} // namespace mf
