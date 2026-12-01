#include "Compositor.h"

#include "Thumbnailer.h"
#include "VideoDecoder.h"

#include <QPainter>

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
    QPainter p(&frame);
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    auto fitRect = [&](QSize content) {
        const QSize s = content.scaled(outSize, Qt::KeepAspectRatio);
        return QRect((outSize.width() - s.width()) / 2, (outSize.height() - s.height()) / 2, s.width(), s.height());
    };

    for (const Track& track : ctx.timeline.tracks) {
        if (track.type != TrackType::Video || track.hidden)
            continue;
        const Clip* clip = clipAt(track, t);
        if (!clip || !clip->enabled)
            continue;
        const auto mit = ctx.media.constFind(clip->mediaId);
        if (mit == ctx.media.constEnd())
            continue;
        const MediaRef& m = mit.value();
        if (m.missing) {
            p.fillRect(frame.rect(), QColor(0x5a, 0x10, 0x10));
            p.setPen(Qt::white);
            p.drawText(frame.rect(), Qt::AlignCenter, QStringLiteral("Media offline\n%1").arg(m.path.section('/', -1)));
            continue;
        }
        QImage img;
        if (m.type == MediaType::Video) {
            const bool proxy = ctx.useProxies && !m.proxyPath.isEmpty();
            if (VideoDecoder* d = decoderFor(proxy ? m.proxyPath : m.path))
                img = d->frameAt(clip->sourceIn + (t - clip->start), outSize);
        } else if (m.type == MediaType::Image || m.type == MediaType::Vector) {
            img = still(m, outSize);
        }
        if (!img.isNull())
            p.drawImage(fitRect(img.size()), img);
    }
    return frame;
}

} // namespace mf
