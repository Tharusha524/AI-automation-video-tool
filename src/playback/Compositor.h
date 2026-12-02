#pragma once
// Builds the preview image for one timeline time: video tracks are drawn
// bottom to top, each clip fitted into the canvas (aspect ratio preserved).
//
// Phase 3 uses a CPU compositor (QPainter) because it only needs to stack
// clips. The GPU (OpenGL) compositor for effects, transforms and blend modes
// replaces it in Phases 4-5 behind the same interface.
// Not thread-safe: owned by one render thread.

#include "Effects.h"
#include "Layers.h"
#include "RenderContext.h"

#include <QImage>

#include <memory>

namespace mf {

class VideoDecoder;

class Compositor {
public:
    explicit Compositor(int decoderThreads = 2, int maxOpenDecoders = 8);
    ~Compositor();

    // transparentBackground: start from transparent instead of black (export
    // with an alpha channel).
    QImage render(const RenderContext& ctx, Flicks t, QSize outSize, bool transparentBackground = false);
    void releaseResources();
    int openDecoders() const { return int(m_decoders.size()); }

private:
    void drawContent(QPainter& p, const RenderContext& ctx, const LayerState& L, Flicks t, const QTransform& view,
                     Flicks contentTime);
    QImage renderLayer(const RenderContext& ctx, const LayerState& L, const LayerLook& look, Flicks t, QSize outSize,
                       const QTransform& view, const LayerIndex& index, const EffectContext& ec);
    QImage buildMask(const LayerState& L, const LayerLook& look, Flicks t, QSize outSize, const QTransform& view,
                     double scale);
    VideoDecoder* decoderFor(const QString& path);
    QImage still(const MediaRef& m, QSize box);

    struct DecoderEntry {
        std::shared_ptr<VideoDecoder> decoder;
        quint64 lastUse = 0;
        bool failed = false;
    };
    QHash<QString, DecoderEntry> m_decoders;
    QHash<QString, QImage> m_stills;
    int m_threads;
    int m_maxDecoders;
    quint64 m_tick = 0;
};

} // namespace mf
