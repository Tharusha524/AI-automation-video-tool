#pragma once
// Layer evaluation and drawing shared by the compositor (rendering) and the
// UI (hit-testing and on-canvas handles), so what you see is what you grab.
//
// Coordinates: canvas pixels, origin top-left. Each layer's content is
// centred on its own origin; its world transform is
//   T(canvas centre) * L(parent chain...) * L(layer)
//   L = T(position) * R(rotation) * S(scale) * T(-anchor)

#include "LayerContent.h"
#include "RenderContext.h"

#include <QPainterPath>
#include <QRectF>
#include <QTransform>

#include <memory>

class QPainter;

namespace mf {

struct LayerState {
    const Clip* clip = nullptr;
    QString trackId;
    QTransform world;    // content coordinates -> canvas pixels
    QRectF content;      // full content rectangle (centred on 0,0)
    QRectF visible;      // content after cropping
    double opacity = 1.0;
    bool is3D = false;
    double distance = 0.0;  // 3D: distance from the camera (larger = farther)
    double depthBlur = 0.0; // depth-of-field blur radius (canvas px)
    bool fixedOrder = false; // track matte pairs / adjustment layers keep their place
};

// Lookups shared by all layers of one frame.
struct LayerIndex {
    QHash<QString, const Clip*> byId;    // video clips by id (parents)
    const Clip* camera = nullptr;        // active camera clip, if any
};
LayerIndex indexLayers(const RenderContext& ctx, Flicks t);

// One clip's state at time t (the clip need not cover t: used for
// transitions and motion-blur samples). Returns false if invisible.
bool evaluateClip(const RenderContext& ctx, const QString& trackId, const Clip& clip, Flicks t,
                  const LayerIndex& index, LayerState* out);

// Visible video-track layers at time t, bottom to top (cameras excluded).
QVector<LayerState> evaluateLayers(const RenderContext& ctx, Flicks t);

// Layer transform helpers
QTransform localTransform(const Clip& c, Flicks t);
// Closed bezier outline of a path mask (mask-local coordinates).
QPainterPath maskPointsPath(const QVector<MaskPoint>& points);
QRectF contentRect(const RenderContext& ctx, const Clip& c, Flicks t);

// -------------------------------------------------------------- text
struct TextElement {
    QPainterPath path;   // centred-layout coordinates
    QRectF bounds;
    int charIndex = 0;   // first grapheme in the element
    int wordIndex = 0;
    int lineIndex = 0;
};

struct TextLayoutResult {
    QVector<TextElement> chars;  // one per visible grapheme
    QVector<TextElement> words;
    QVector<TextElement> lines;
    QRectF bounds;
    int charCount = 0, wordCount = 0, lineCount = 0;
};

// Thread-safe, cached.
std::shared_ptr<const TextLayoutResult> layoutText(const TextStyle& style, double tracking);

// Per-unit animator state.
struct UnitState {
    double opacity = 1.0;
    double dx = 0.0, dy = 0.0;
    double scale = 1.0;
    bool scramble = false; // show a random character instead (Scramble)
    double glitch = 0.0;   // 0..1 colour-split strength (Glitch)
    int step = 0;          // changes ~20x per second (for flicker / scramble)
};
UnitState evaluateTextAnimation(const TextAnimation& a, bool isIn, int unitIndex, int unitCount, double localSec,
                                double clipSec, double fontSize);

// pathOffset: shifts text along its arc / wave (the "Path Offset" property).
void drawText(QPainter& p, const TextStyle& style, double tracking, double localSec, double clipSec,
              double pathOffset = 0.0);
// Bounds of the text as drawn (follows arcs / waves).
QRectF textBounds(const TextStyle& style, double tracking, double pathOffset);
// Per-character placement on the text path (identity when straight).
QTransform textPathTransform(const TextStyle& style, QPointF charCentre, double pathOffset);

// ---------------------------------------------------------- particles
void drawParticles(QPainter& p, const struct ParticleStyle& style, double seconds);

// ------------------------------------------------------------- shapes
QPainterPath shapePath(const ShapeStyle& s);
// Portion of the outline between start% and end% of its length.
QPainterPath trimPath(const QPainterPath& path, double startPercent, double endPercent);
void drawShape(QPainter& p, const ShapeStyle& s, double trimStart, double trimEnd);

} // namespace mf
