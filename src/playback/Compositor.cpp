#include "Compositor.h"

#include "Particles.h"

#include "Layers.h"
#include "Thumbnailer.h"
#include "VideoDecoder.h"
#include "Effects.h"
#include "ImageOps.h"

#include <QPainter>
#include <QPainterPath>
#include <QSet>

#include <cmath>

namespace mf {

const Clip* clipAt(const Track& track, Flicks t)
{
    // Clips are sorted and non-overlapping: binary search by start.
    const auto& clips = track.clips;
    auto it = std::upper_bound(clips.begin(), clips.end(), t, [](Flicks v, const Clip& c) { return v < c.start; });
    if (it == clips.begin())
        return nullptr;
    --it;
    return it->contains(t) ? &*it : nullptr;
}

Compositor::Compositor(int decoderThreads, int maxOpenDecoders)
    : m_threads(decoderThreads), m_maxDecoders(std::max(1, maxOpenDecoders))
{
}

Compositor::~Compositor() = default;

void Compositor::releaseResources()
{
    m_decoders.clear();
    m_stills.clear();
}

VideoDecoder* Compositor::decoderFor(const QString& path)
{
    auto it = m_decoders.find(path);
    if (it == m_decoders.end()) {
        // Bound the number of open files: close the least recently used.
        if (m_decoders.size() >= m_maxDecoders) {
            auto oldest = m_decoders.begin();
            for (auto i = m_decoders.begin(); i != m_decoders.end(); ++i)
                if (i->lastUse < oldest->lastUse)
                    oldest = i;
            m_decoders.erase(oldest);
        }
        DecoderEntry e;
        e.decoder = std::make_shared<VideoDecoder>();
        QString err;
        if (!e.decoder->open(path, m_threads, &err)) {
            qWarning() << "Cannot open video for preview:" << path << err;
            e.failed = true;
        }
        it = m_decoders.insert(path, std::move(e));
    }
    it->lastUse = ++m_tick;
    return it->failed ? nullptr : it->decoder.get();
}

QImage Compositor::still(const MediaRef& m, QSize box)
{
    const QString key = QStringLiteral("%1|%2x%3").arg(m.path).arg(box.width()).arg(box.height());
    if (auto it = m_stills.constFind(key); it != m_stills.constEnd())
        return it.value();
    if (m_stills.size() > 64)
        m_stills.clear(); // simple bound; stills are cheap to reload
    QImage img = m.type == MediaType::Vector ? renderSvg(m.path, box) : loadScaledImage(m.path, box);
    if (!img.isNull() && img.format() != QImage::Format_ARGB32_Premultiplied)
        img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    m_stills.insert(key, img);
    return img;
}

namespace {
QPainter::CompositionMode compositionFor(BlendMode m)
{
    switch (m) {
    case BlendMode::Normal: return QPainter::CompositionMode_SourceOver;
    case BlendMode::Add: return QPainter::CompositionMode_Plus;
    case BlendMode::Multiply: return QPainter::CompositionMode_Multiply;
    case BlendMode::Screen: return QPainter::CompositionMode_Screen;
    case BlendMode::Overlay: return QPainter::CompositionMode_Overlay;
    case BlendMode::Darken: return QPainter::CompositionMode_Darken;
    case BlendMode::Lighten: return QPainter::CompositionMode_Lighten;
    case BlendMode::Difference: return QPainter::CompositionMode_Difference;
    case BlendMode::SoftLight: return QPainter::CompositionMode_SoftLight;
    case BlendMode::HardLight: return QPainter::CompositionMode_HardLight;
    case BlendMode::ColorDodge: return QPainter::CompositionMode_ColorDodge;
    case BlendMode::ColorBurn: return QPainter::CompositionMode_ColorBurn;
    case BlendMode::Exclusion: return QPainter::CompositionMode_Exclusion;
    }
    return QPainter::CompositionMode_SourceOver;
}

QImage transparentImage(QSize s)
{
    QImage i(s, QImage::Format_ARGB32_Premultiplied);
    i.fill(Qt::transparent);
    return i;
}

// Multiplies the image's coverage by `mask`'s alpha.
void applyAlphaMask(QImage& image, const QImage& mask)
{
    QPainter p(&image);
    p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    p.drawImage(0, 0, mask);
}

const Track* trackById(const RenderContext& ctx, const QString& id)
{
    for (const Track& t : ctx.timeline.tracks)
        if (t.id == id)
            return &t;
    return nullptr;
}

// Clip on the same track that ends exactly where `c` starts (or starts where it ends).
const Clip* adjacent(const Track& track, const Clip& c, bool before)
{
    for (const Clip& o : track.clips) {
        if (before && o.end() == c.start && o.enabled)
            return &o;
        if (!before && o.start == c.end() && o.enabled)
            return &o;
    }
    return nullptr;
}
} // namespace

void Compositor::drawContent(QPainter& p, const RenderContext& ctx, const LayerState& L, Flicks t,
                             const QTransform& view, Flicks contentTime)
{
    const Clip& c = *L.clip;
    const QTransform toDevice = L.world * view;
    auto bucket = [](QSizeF s) {
        // Decode size: the layer's on-screen size, rounded up to 64 px so
        // small scale animations reuse cached images.
        auto up = [](double v) { return std::max(64, int(std::ceil(v / 64.0)) * 64); };
        return QSize(up(s.width()), up(s.height()));
    };
    p.save();
    p.setTransform(toDevice);
    if (L.visible != L.content)
        p.setClipRect(L.visible);
    switch (c.kind) {
    case ClipKind::Media: {
        const auto mit = ctx.media.constFind(c.mediaId);
        if (mit == ctx.media.constEnd())
            break;
        const MediaRef& m = mit.value();
        if (m.missing) {
            p.fillRect(L.content, QColor(0x5a, 0x10, 0x10));
            p.setPen(Qt::white);
            QFont f = p.font();
            f.setPixelSize(std::max(12, int(L.content.height() / 14)));
            p.setFont(f);
            p.drawText(L.content, Qt::AlignCenter, QStringLiteral("Media offline\n%1").arg(m.path.section('/', -1)));
            break;
        }
        const QSize want = bucket(toDevice.mapRect(L.content).size());
        QImage img;
        if (m.type == MediaType::Video) {
            const bool proxy = ctx.useProxies && !m.proxyPath.isEmpty();
            if (VideoDecoder* d = decoderFor(proxy ? m.proxyPath : m.path))
                img = d->frameAt(c.mediaTime(contentTime), want);
        } else if (m.type == MediaType::Image || m.type == MediaType::Vector) {
            img = still(m, want);
        }
        if (!img.isNull())
            p.drawImage(L.content, img);
        break;
    }
    case ClipKind::Text: {
        const TextStyle style = TextStyle::fromJson(c.content);
        drawText(p, style, c.value(prop::Tracking, t), time::toSeconds(c.sourceTime(t)),
                 time::toSeconds(c.sourceTime(c.end())), c.value(prop::PathOffset, t));
        break;
    }
    case ClipKind::Shape:
        drawShape(p, ShapeStyle::fromJson(c.content), c.value(prop::TrimStart, t), c.value(prop::TrimEnd, t));
        break;
    case ClipKind::Solid:
        p.fillRect(L.content, QColor::fromRgba(SolidStyle::fromJson(c.content).color));
        break;
    case ClipKind::Particles:
        drawParticles(p, ParticleStyle::fromJson(c.content), time::toSeconds(c.sourceTime(t) - c.sourceIn));
        break;
    case ClipKind::Adjustment:
    case ClipKind::Camera:
        break;
    }
    p.restore();
}

QImage Compositor::buildMask(const LayerState& L, const LayerLook& look, Flicks t, QSize outSize,
                             const QTransform& view, double scale)
{
    QImage result;
    const Clip& c = *L.clip;
    for (const MaskRef& m : look.masks) {
        auto v = [&](const QString& k) { return c.value(maskPropertyName(m.uid, k), t); };
        const double w = v("w") > 0 ? v("w") : L.content.width();
        const double h = v("h") > 0 ? v("h") : L.content.height();
        QPainterPath shape;
        const QRectF r(-w / 2, -h / 2, w, h);
        if (m.shape == MaskRef::Shape::Path)
            shape = maskPointsPath(m.points);
        else if (m.shape == MaskRef::Shape::Ellipse)
            shape.addEllipse(r);
        else
            shape.addRect(r);
        QTransform local;
        local.translate(v("x"), v("y"));
        local.rotate(v("rotation"));

        QImage one = transparentImage(outSize);
        {
            QPainter mp(&one);
            mp.setRenderHint(QPainter::Antialiasing);
            mp.setTransform(local * L.world * view);
            mp.fillPath(shape, QColor(255, 255, 255, std::clamp(int(std::lround(v("opacity") * 2.55)), 0, 255)));
        }
        img::blur(one, v("feather") * scale);
        if (m.invert) {
            QImage inv = transparentImage(outSize);
            inv.fill(Qt::white);
            QPainter ip(&inv);
            ip.setCompositionMode(QPainter::CompositionMode_DestinationOut);
            ip.drawImage(0, 0, one);
            ip.end();
            one = inv;
        }
        if (result.isNull()) {
            result = transparentImage(outSize);
            if (m.mode == MaskRef::Mode::Subtract)
                result.fill(Qt::white);
            else {
                result = one;
                continue;
            }
        }
        QPainter rp(&result);
        rp.setCompositionMode(m.mode == MaskRef::Mode::Add        ? QPainter::CompositionMode_SourceOver
                              : m.mode == MaskRef::Mode::Subtract ? QPainter::CompositionMode_DestinationOut
                                                                  : QPainter::CompositionMode_DestinationIn);
        rp.drawImage(0, 0, one);
    }
    return result;
}

QImage Compositor::renderLayer(const RenderContext& ctx, const LayerState& L, const LayerLook& look, Flicks t,
                               QSize outSize, const QTransform& view, const LayerIndex& index,
                               const EffectContext& ec)
{
    QImage image = transparentImage(outSize);
    {
        QPainter p(&image);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
        bool blurred = false;
        if (look.motionBlur && ctx.motionBlurSamples > 1) {
            // Sample the layer's motion across a 180-degree shutter (half a
            // frame) and average. The content itself stays at time t.
            const int n = ctx.motionBlurSamples;
            const Flicks shutter = time::frameDuration(ctx.fps) / 2;
            QVector<LayerState> samples;
            bool moving = false;
            for (int k = 0; k < n; ++k) {
                const Flicks tk = t + Flicks((double(k) / (n - 1) - 0.5) * double(shutter));
                LayerState s;
                if (!evaluateClip(ctx, L.trackId, *L.clip, tk, index, &s))
                    continue;
                moving = moving || !qFuzzyCompare(s.world.m11(), L.world.m11()) ||
                         std::abs(s.world.dx() - L.world.dx()) > 0.05 || std::abs(s.world.dy() - L.world.dy()) > 0.05 ||
                         !qFuzzyCompare(s.world.m12() + 2.0, L.world.m12() + 2.0);
                samples.push_back(s);
            }
            if (moving && samples.size() > 1) {
                p.setCompositionMode(QPainter::CompositionMode_Plus);
                p.setOpacity(1.0 / samples.size());
                for (const LayerState& s : samples)
                    drawContent(p, ctx, s, t, view, t);
                blurred = true;
            }
        }
        if (!blurred)
            drawContent(p, ctx, L, t, view, t);
    }
    if (!look.masks.isEmpty()) {
        const QImage mask = buildMask(L, look, t, outSize, view, ec.scale);
        if (!mask.isNull())
            applyAlphaMask(image, mask);
    }
    for (const EffectRef& e : look.effects) {
        if (!e.enabled)
            continue;
        const Clip& c = *L.clip;
        const EffectDef* def = findEffect(e.type);
        applyEffect(e.type, image,
                    [&](const QString& key) {
                        const QString name = effectPropertyName(e.uid, key);
                        if (c.props.contains(name))
                            return c.value(name, t);
                        if (def)
                            for (const ParamDef& pd : def->params)
                                if (pd.key == key)
                                    return pd.def;
                        return 0.0;
                    },
                    e.settings, ec);
    }
    if (L.depthBlur > 0.3)
        img::blur(image, L.depthBlur * ec.scale);
    return image;
}

QImage Compositor::render(const RenderContext& ctx, Flicks t, QSize outSize, bool transparentBackground)
{
    QImage frame(outSize, QImage::Format_ARGB32_Premultiplied);
    frame.fill(transparentBackground ? Qt::transparent : Qt::black);
    if (ctx.canvas.isEmpty())
        return frame;
    const QTransform view = QTransform::fromScale(double(outSize.width()) / ctx.canvas.width(),
                                                  double(outSize.height()) / ctx.canvas.height());
    EffectContext ec;
    ec.scale = double(outSize.width()) / ctx.canvas.width();
    ec.timeSec = time::toSeconds(t);
    ec.frame = time::flicksToFrame(t, ctx.fps.isValid() ? ctx.fps : Rational{30, 1});

    const LayerIndex index = indexLayers(ctx, t);
    const QVector<LayerState> layers = evaluateLayers(ctx, t);
    QVector<LayerLook> looks;
    looks.reserve(layers.size());
    for (const LayerState& L : layers)
        looks.push_back(LayerLook::fromJson(L.clip->look));

    // A layer with a track matte uses the layer directly above; that layer is
    // then not drawn on its own.
    QSet<int> matteSources;
    for (int i = 0; i + 1 < layers.size(); ++i)
        if (looks[i].matte != MatteMode::None)
            matteSources.insert(i + 1);

    for (int i = 0; i < layers.size(); ++i) {
        if (matteSources.contains(i))
            continue;
        const LayerState& L = layers[i];
        const LayerLook& look = looks[i];
        const Clip& c = *L.clip;

        // ---- adjustment layer: effects on everything below
        if (c.kind == ClipKind::Adjustment) {
            QImage adjusted = frame.copy();
            for (const EffectRef& e : look.effects) {
                if (!e.enabled)
                    continue;
                const EffectDef* def = findEffect(e.type);
                applyEffect(e.type, adjusted,
                            [&](const QString& key) {
                                const QString name = effectPropertyName(e.uid, key);
                                if (c.props.contains(name))
                                    return c.value(name, t);
                                if (def)
                                    for (const ParamDef& pd : def->params)
                                        if (pd.key == key)
                                            return pd.def;
                                return 0.0;
                            },
                            e.settings, ec);
            }
            if (!look.masks.isEmpty()) {
                const QImage mask = buildMask(L, look, t, outSize, view, ec.scale);
                if (!mask.isNull())
                    applyAlphaMask(adjusted, mask);
            }
            QPainter p(&frame);
            p.setOpacity(L.opacity);
            p.setCompositionMode(compositionFor(look.blend));
            p.drawImage(0, 0, adjusted);
            continue;
        }

        // ---- transitions
        const Track* track = trackById(ctx, L.trackId);
        double inP = -1, outP = -1;
        const Clip* prev = nullptr;
        if (look.in.active() && t < c.start + look.in.duration) {
            inP = double(t - c.start) / double(look.in.duration);
            prev = track ? adjacent(*track, c, true) : nullptr;
        }
        if (look.out.active() && t >= c.end() - look.out.duration) {
            const Clip* next = track ? adjacent(*track, c, false) : nullptr;
            const bool nextTakesOver = next && LayerLook::fromJson(next->look).in.active();
            if (!nextTakesOver)
                outP = double(t - (c.end() - look.out.duration)) / double(look.out.duration);
        }
        const bool offscreen = !look.effects.isEmpty() || !look.masks.isEmpty() || look.matte != MatteMode::None ||
                               look.blend != BlendMode::Normal || look.motionBlur || L.depthBlur > 0.3 ||
                               inP >= 0 || outP >= 0;
        if (!offscreen) {
            // Fast path: draw straight into the frame.
            QPainter p(&frame);
            p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
            p.setOpacity(L.opacity);
            drawContent(p, ctx, L, t, view, t);
            continue;
        }

        QImage image = renderLayer(ctx, L, look, t, outSize, view, index, ec);
        double opacity = L.opacity;
        if (inP >= 0 || outP >= 0) {
            // Bake opacity so the transition mixes the visible results.
            auto bake = [](QImage& im, double o) {
                if (o >= 1.0)
                    return;
                QImage t2 = transparentImage(im.size());
                QPainter bp(&t2);
                bp.setOpacity(o);
                bp.drawImage(0, 0, im);
                bp.end();
                im = t2;
            };
            bake(image, opacity);
            opacity = 1.0;
            if (inP >= 0) {
                QImage a;
                if (prev) {
                    LayerState ps;
                    if (evaluateClip(ctx, L.trackId, *prev, t, index, &ps)) {
                        const LayerLook pl = LayerLook::fromJson(prev->look);
                        a = renderLayer(ctx, ps, pl, t, outSize, view, index, ec);
                        bake(a, ps.opacity);
                    }
                }
                image = applyTransition(look.in.type, a, image, inP, Direction(look.in.direction), ec);
            }
            if (outP >= 0) {
                // Played as the "in" transition in reverse, towards nothing.
                // Mirror the direction so "Right" means the layer leaves to the right.
                static const Direction mirrored[] = {Direction::Right, Direction::Left, Direction::Down, Direction::Up};
                image = applyTransition(look.out.type, QImage(), image, 1.0 - outP,
                                        mirrored[std::clamp(look.out.direction, 0, 3)], ec);
            }
        }

        // ---- track matte (layer above)
        if (look.matte != MatteMode::None && i + 1 < layers.size()) {
            const LayerState& M = layers[i + 1];
            const QImage src = renderLayer(ctx, M, looks[i + 1], t, outSize, view, index, ec);
            QImage alpha = transparentImage(outSize);
            const bool luma = look.matte == MatteMode::Luma || look.matte == MatteMode::LumaInverted;
            const bool inverted = look.matte == MatteMode::AlphaInverted || look.matte == MatteMode::LumaInverted;
            for (int y = 0; y < outSize.height(); ++y) {
                const auto* s = reinterpret_cast<const quint32*>(src.constScanLine(y));
                auto* d = reinterpret_cast<quint32*>(alpha.scanLine(y));
                for (int x = 0; x < outSize.width(); ++x) {
                    const quint32 px = s[x];
                    int a = int(px >> 24);
                    if (luma) // premultiplied luma already includes coverage
                        a = int(0.2126 * ((px >> 16) & 255) + 0.7152 * ((px >> 8) & 255) + 0.0722 * (px & 255));
                    if (inverted)
                        a = 255 - a;
                    d[x] = img::pack(a, a, a, a);
                }
            }
            applyAlphaMask(image, alpha);
        }

        QPainter p(&frame);
        p.setOpacity(opacity);
        p.setCompositionMode(compositionFor(look.blend));
        p.drawImage(0, 0, image);
    }
    return frame;
}

} // namespace mf
