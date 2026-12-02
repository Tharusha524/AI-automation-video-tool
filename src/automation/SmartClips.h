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
// "Prefer people": moments with (bigger, smiling) faces score higher; adds to
// an existing wish (the higher of both counts). Needs analysed faces.
void applyPeople(ClipAnalysis& a);
// How strongly a frame shows people: face size and smile (0..1).
double peopleScore(const FrameFaces& f);

// ---- Story order (rule based, no language model)
// Each clip gets a role; the roles follow a story: where we are, who, what
// happens, how people react, the details, the end.
enum class StoryRole { Establishing = 0, Introduction, Action, Reaction, Detail, Ending };
constexpr int kStoryRoles = 6;
QString storyRoleName(StoryRole r);
// CLIP descriptions for each role (several per role).
const QVector<QStringList>& storyRolePrompts();
// The role sequence for a template category ("Advertising", "Events", "Sport"...).
QVector<StoryRole> storySequence(const QString& category);

struct StoryClip {
    QString id;
    StoryRole role = StoryRole::Action;
    double importance = 1.0; // scene length factor (0.75 .. 1.5)
};
struct StoryPlan {
    QVector<StoryClip> clips; // in story order
    QStringList ids() const;
    QHash<QString, double> weights() const; // id -> scene length factor
};

// roleScores: per clip, how well it matches each role (0..1, e.g. CLIP
// softmax over the role prompts). Motion (activity) and quality from the
// analysis refine it. Clips without scores get roles from motion only.
StoryPlan planStory(const QStringList& ids, const QHash<QString, ClipAnalysis>& analysis,
                    const QHash<QString, QVector<double>>& roleScores, const QString& category);

// ---- Auto Edit: which built-in style fits the clips
// CLIP descriptions per style ("event": people, parties, travel, sport;
// "product": products, food, fashion).
const QVector<std::pair<QString, QStringList>>& autoStylePrompts();
struct AutoStyleChoice {
    QString templateId;   // "event-slideshow", "product-ad" or "social-ad"
    QString why;          // for the status bar / log
};
// perClip: style key -> how well the clip matches it (0..1). format: 0 =
// automatic (vertical when most clips are vertical), 1 = landscape, 2 = vertical.
AutoStyleChoice chooseAutoStyle(const QVector<QHash<QString, double>>& perClip, int verticalClips, int totalClips,
                                int format);

SmartOrderResult smartOrder(const QStringList& ids, const QHash<QString, ClipAnalysis>& analysis,
                            const SmartOrderOptions& options = {});

} // namespace mf
