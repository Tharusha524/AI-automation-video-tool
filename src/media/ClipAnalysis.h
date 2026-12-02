#pragma once
// "Best moments" of a video (classic analysis, no AI).
//
// The video is sampled a few times per second at a small size and every
// sample gets scores for sharpness, exposure, colour, steadiness and
// activity; shot changes are found from colour changes. For a scene of a
// given length, bestStart() then finds the stretch with the best pictures
// that doesn't cross a shot change: no blurry, dark or shaky parts, no cut
// in the middle of a scene.
//
// Photos get the same picture scores (one sample), so clips and photos can
// be compared when ordering.

#include "Flicks.h"

#include <QImage>
#include <QJsonObject>
#include <QRectF>
#include <QString>
#include <QVector>

#include <atomic>
#include <functional>

namespace mf {

struct MomentSample {
    Flicks time = 0;        // source time
    float sharpness = 0;    // 0..1
    float exposure = 0;     // 0..1 (1 = well exposed)
    float colour = 0;       // 0..1 (contrast + colourfulness)
    float steadiness = 1;   // 0..1 (1 = no camera shake)
    float activity = 0;     // 0..1 (something moves)
    float score = 0;        // combined 0..1
};

// Faces in one analysed frame (AI, optional).
struct FrameFaces {
    Flicks time = 0;
    int count = 0;
    QRectF main;      // the biggest face, as a fraction of the frame (0..1)
    float smile = 0;  // 0..1, how much the main face smiles (a ranking hint)
};

struct ClipAnalysis {
    bool valid = false;
    Flicks duration = 0;
    double sampleRate = 4;          // samples per second
    QVector<MomentSample> samples;
    QVector<Flicks> cuts;           // shot changes (source time)
    double quality = 0;             // overall picture quality 0..1 (the best moments)
    QVector<float> embedding;       // optional AI description (CLIP), empty without AI
    // Optional CLIP description of one frame per second (for "look for ...").
    QVector<Flicks> frameTimes;
    QVector<QVector<float>> frameEmbeddings;
    // How well each sample matches what the user looks for (0..1), filled in
    // per request (not saved). Empty = choose by picture quality only.
    QVector<float> relevance;
    QVector<FrameFaces> faces;  // one entry per described frame (empty without the face model)
    bool facesDone = false;

    // The faces nearest to source time t (nullptr when none were analysed).
    const FrameFaces* facesAt(Flicks t) const;

    // Score of one sample as used for choosing: picture quality, or with a
    // wish: relevance, but only on usable pictures (blurry / dark ones can't win).
    double effectiveScore(int sample) const;

    // Best start for a scene of `length` (source time). Never crosses a shot
    // change unless no shot is long enough; prefers the middle when equal.
    Flicks bestStart(Flicks length) const;
    // Average score of [start, start + length).
    double scoreOf(Flicks start, Flicks length) const;

    QJsonObject toJson() const;
    static ClipAnalysis fromJson(const QJsonObject& o);
};

// Picture scores of one image (used for photos and for each video sample).
MomentSample scorePicture(const QImage& img);

// Analyses a video (or a photo). Thread-safe; progress 0..1.
ClipAnalysis analyseClip(const QString& path, bool isVideo, const std::atomic<bool>* cancel = nullptr,
                         const std::function<void(double)>& progress = {});

} // namespace mf
