#include "Compositor.h"

#include "Layers.h"
#include "Thumbnailer.h"
#include "VideoDecoder.h"

#include <QPainter>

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

QImage Compositor::render(const RenderContext& ctx, Flicks t, QSize outSize)
{
    QImage frame(outSize, QImage::Format_RGB32);
    frame.fill(Qt::black);
    if (ctx.canvas.isEmpty())
        return frame;
    QPainter p(&frame);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    const QTransform view = QTransform::fromScale(double(outSize.width()) / ctx.canvas.width(),
                                                  double(outSize.height()) / ctx.canvas.height());

    // Requested decode size: the layer's size on screen, rounded up to a
    // 64 px step so small scale animations reuse cached images.
    auto bucket = [](QSizeF s) {
        auto up = [](double v) { return std::max(64, int(std::ceil(v / 64.0)) * 64); };
        return QSize(up(s.width()), up(s.height()));
    };

    for (const LayerState& L : evaluateLayers(ctx, t)) {
        const Clip& c = *L.clip;
        const QTransform toDevice = L.world * view;
        p.save();
        p.setTransform(toDevice);
        p.setOpacity(L.opacity);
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
                    img = d->frameAt(c.sourceTime(t), want);
            } else if (m.type == MediaType::Image || m.type == MediaType::Vector) {
                img = still(m, want);
            }
            if (!img.isNull())
                p.drawImage(L.content, img);
            break;
        }
        case ClipKind::Text: {
            const TextStyle style = TextStyle::fromJson(c.content);
            const double localSec = time::toSeconds(c.sourceTime(t));
            const double clipSec = time::toSeconds(c.sourceIn + c.duration);
            drawText(p, style, c.value(prop::Tracking, t), localSec, clipSec);
            break;
        }
        case ClipKind::Shape:
            drawShape(p, ShapeStyle::fromJson(c.content), c.value(prop::TrimStart, t), c.value(prop::TrimEnd, t));
            break;
        case ClipKind::Solid:
            p.fillRect(L.content, QColor::fromRgba(SolidStyle::fromJson(c.content).color));
            break;
        }
        p.restore();
    }
    return frame;
}

} // namespace mf
