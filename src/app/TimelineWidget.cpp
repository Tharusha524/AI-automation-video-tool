#include "TimelineWidget.h"

#include "AudioGain.h"
#include "Particles.h"
#include "EffectsPanel.h"
#include "MediaListModel.h"
#include "Project.h"
#include "ThumbnailCache.h"
#include "TimelineCommands.h"
#include "Waveform.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>

#include <cmath>

namespace mf {

namespace {
constexpr int kTrackHeight = 58;
constexpr int kEdgeZone = 6;
constexpr Flicks S = kFlicksPerSecond;

const QColor kBg(0x17, 0x18, 0x1b);
const QColor kLaneA(0x1f, 0x20, 0x24);
const QColor kLaneB(0x1c, 0x1d, 0x20);
const QColor kHeader(0x24, 0x25, 0x29);
const QColor kPlayhead(0xff, 0x4d, 0x4d);
const QColor kSnap(0xff, 0xd5, 0x4f);

QColor clipColour(MediaType t)
{
    switch (t) {
    case MediaType::Video: return QColor(0x2f, 0x5d, 0x8a);
    case MediaType::Image: return QColor(0x6a, 0x4c, 0x93);
    case MediaType::Vector: return QColor(0x8a, 0x4c, 0x7a);
    case MediaType::Audio: return QColor(0x2e, 0x7d, 0x5b);
    default: return QColor(0x55, 0x55, 0x55);
    }
}

QStringList mediaIdsFromMime(const QMimeData* md)
{
    if (!md || !md->hasFormat(QString::fromLatin1(kMediaMimeType)))
        return {};
    return QString::fromUtf8(md->data(QString::fromLatin1(kMediaMimeType))).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}
} // namespace

TimelineWidget::TimelineWidget(ThumbnailCache* thumbs, WaveformCache* waves, QWidget* parent)
    : QWidget(parent), m_thumbs(thumbs), m_waves(waves)
{
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::ClickFocus);
    setMinimumHeight(kRulerHeight + 2 * kTrackHeight);
    connect(m_thumbs, &ThumbnailCache::thumbnailReady, this, qOverload<>(&QWidget::update));
    connect(m_waves, &WaveformCache::ready, this, qOverload<>(&QWidget::update));
}

void TimelineWidget::setProject(Project* project)
{
    if (m_project)
        disconnect(m_project->timeline(), nullptr, this, nullptr);
    m_project = project;
    m_selection.clear();
    m_playhead = 0;
    m_scroll = 0;
    if (project) {
        connect(project->timeline(), &Timeline::changed, this, [this] {
            // Drop selected clips that no longer exist (undo, delete...).
            QSet<QString> alive;
            for (const QString& id : std::as_const(m_selection))
                if (m_project->timeline()->findClip(id))
                    alive.insert(id);
            if (alive != m_selection) {
                m_selection = alive;
                emit selectionChanged();
            }
            rebuildRows();
            update();
            emit viewChanged();
        });
        connect(project, &Project::mediaChanged, this, qOverload<>(&QWidget::update));
    }
    rebuildRows();
    update();
    emit viewChanged();
}

// ================================================================ geometry
void TimelineWidget::rebuildRows()
{
    m_rows.clear();
    if (!m_project)
        return;
    const auto& tracks = m_project->timeline()->tracks();
    int y = kRulerHeight;
    // Video tracks: top track = highest (drawn last) first.
    for (int i = int(tracks.size()) - 1; i >= 0; --i)
        if (tracks[i].type == TrackType::Video) {
            m_rows.push_back({tracks[i].id, TrackType::Video, y, kTrackHeight});
            y += kTrackHeight;
        }
    y += 6; // separator between video and audio
    for (const Track& t : tracks)
        if (t.type == TrackType::Audio) {
            m_rows.push_back({t.id, TrackType::Audio, y, kTrackHeight});
            y += kTrackHeight;
        }
    setMinimumHeight(std::min(y + 4, kRulerHeight + 6 * kTrackHeight));
}

void TimelineWidget::resizeEvent(QResizeEvent*)
{
    setScrollTime(m_scroll);
    emit viewChanged();
}

const TimelineWidget::Row* TimelineWidget::rowAt(int y) const
{
    for (const Row& r : m_rows)
        if (y >= r.y && y < r.y + r.h)
            return &r;
    return nullptr;
}

QRect TimelineWidget::areaFor(const QString& trackId, Flicks start, Flicks end) const
{
    const Row* r = rowFor(trackId);
    if (!r)
        return {};
    const int x0 = xFor(start), x1 = std::max(x0 + 4, xFor(end));
    return QRect(QPoint(x0, r->y + 2), QPoint(x1, r->y + r->h - 3));
}

const TimelineWidget::Row* TimelineWidget::rowFor(const QString& trackId) const
{
    for (const Row& r : m_rows)
        if (r.trackId == trackId)
            return &r;
    return nullptr;
}

int TimelineWidget::xFor(Flicks t) const
{
    return kHeaderWidth + int(std::lround(time::toSeconds(t - m_scroll) * m_pps));
}

Flicks TimelineWidget::timeAt(int x) const
{
    return m_scroll + time::fromSeconds(double(x - kHeaderWidth) / m_pps);
}

Flicks TimelineWidget::frameRound(Flicks t) const
{
    const Rational fps = m_project ? m_project->settings().frameRate : Rational{30, 1};
    const Flicks fd = time::frameDuration(fps);
    return std::max<Flicks>(0, Flicks(std::llround(double(t) / double(fd))) * fd);
}

Flicks TimelineWidget::snapTolerance() const
{
    return time::fromSeconds(8.0 / m_pps); // 8 pixels
}

Flicks TimelineWidget::snapped(Flicks t, const QStringList& exclude, bool* didSnap) const
{
    if (!m_snap || !m_project) {
        if (didSnap) *didSnap = false;
        return t;
    }
    QVector<Flicks> points = edit::snapPoints(m_project->timeline()->tracks(), m_playhead, exclude);
    points += beatSnapPoints(exclude);
    return edit::snap(t, points, snapTolerance(), didSnap);
}

void TimelineWidget::setBeatLookup(BeatLookup lookup)
{
    m_beatLookup = std::move(lookup);
    update();
}

QVector<Flicks> TimelineWidget::beatSnapPoints(const QStringList& excludeClipIds) const
{
    QVector<Flicks> out;
    if (!m_project || !m_beatLookup)
        return out;
    for (const Track& t : m_project->timeline()->tracks()) {
        if (t.type != TrackType::Audio)
            continue;
        for (const Clip& c : t.clips) {
            if (excludeClipIds.contains(c.id))
                continue;
            const MediaItem* m = m_project->findMedia(c.mediaId);
            const BeatInfo* b = m ? m_beatLookup(*m) : nullptr;
            if (!b)
                continue;
            for (Flicks bt : b->beats) {
                const Flicks tl = c.timelineTime(bt);
                if (tl >= c.start && tl <= c.end())
                    out.push_back(tl);
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

QRect TimelineWidget::clipRect(const Row& row, const Clip& c, Flicks offset) const
{
    const int x0 = xFor(c.start + offset);
    const int x1 = xFor(c.end() + offset);
    return QRect(x0, row.y + 2, std::max(2, x1 - x0), row.h - 4);
}

TimelineWidget::Hit TimelineWidget::hitTest(const QPoint& p) const
{
    Hit h;
    const Row* row = rowAt(p.y());
    if (!row || !m_project || p.x() < kHeaderWidth)
        return h;
    h.trackId = row->trackId;
    const Track* t = m_project->timeline()->track(row->trackId);
    if (!t)
        return h;
    for (const Clip& c : t->clips) {
        const QRect r = clipRect(*row, c);
        if (p.x() < r.left() - kEdgeZone / 2 || p.x() > r.right() + kEdgeZone / 2)
            continue;
        h.clipId = c.id;
        if (row->type == TrackType::Audio && r.width() > 30 && p.y() <= r.top() + 22) {
            const int xin = xFor(c.start + time::fromSeconds(c.props.value(prop::FadeIn).value));
            const int xout = xFor(c.end() - time::fromSeconds(c.props.value(prop::FadeOut).value));
            if (std::abs(p.x() - xin) <= 6 && p.x() >= r.left()) {
                h.zone = Hit::FadeIn;
                return h;
            }
            if (std::abs(p.x() - xout) <= 6 && p.x() <= r.right()) {
                h.zone = Hit::FadeOut;
                return h;
            }
        }
        const bool wide = r.width() > 3 * kEdgeZone;
        if (wide && p.x() <= r.left() + kEdgeZone)
            h.zone = Hit::StartEdge;
        else if (wide && p.x() >= r.right() - kEdgeZone)
            h.zone = Hit::EndEdge;
        else
            h.zone = Hit::Body;
        return h;
    }
    return h;
}

// ==================================================================== view
Flicks TimelineWidget::visibleDuration() const
{
    return time::fromSeconds(double(std::max(1, width() - kHeaderWidth)) / m_pps);
}

Flicks TimelineWidget::contentDuration() const
{
    const Flicks d = m_project ? m_project->timeline()->duration() : 0;
    return std::max<Flicks>(d + 10 * S, visibleDuration());
}

void TimelineWidget::setScrollTime(Flicks t)
{
    const Flicks maxScroll = std::max<Flicks>(0, contentDuration() - visibleDuration());
    t = std::clamp<Flicks>(t, 0, maxScroll);
    if (t == m_scroll)
        return;
    m_scroll = t;
    update();
    emit viewChanged();
}

void TimelineWidget::setPixelsPerSecond(double pps, int anchorX)
{
    pps = std::clamp(pps, 2.0, 2000.0);
    if (anchorX < kHeaderWidth)
        anchorX = std::clamp(xFor(m_playhead), kHeaderWidth, width());
    const Flicks anchorTime = timeAt(anchorX);
    m_pps = pps;
    m_scroll = 0;
    setScrollTime(anchorTime - time::fromSeconds(double(anchorX - kHeaderWidth) / m_pps));
    update();
    emit viewChanged();
}

void TimelineWidget::zoomToFit()
{
    const Flicks d = m_project ? m_project->timeline()->duration() : 0;
    const double secs = std::max(5.0, time::toSeconds(d) * 1.05);
    m_scroll = 0;
    setPixelsPerSecond(double(std::max(100, width() - kHeaderWidth - 20)) / secs, kHeaderWidth);
}

void TimelineWidget::setSnapping(bool on)
{
    m_snap = on;
}

void TimelineWidget::setPlayhead(Flicks t)
{
    if (t == m_playhead)
        return;
    const int oldX = xFor(m_playhead);
    m_playhead = t;
    // Keep the playhead visible while playing.
    const int x = xFor(t);
    if (x > width() - 30 && m_drag != Drag::Scrub)
        setScrollTime(t - visibleDuration() / 5);
    else if (x < kHeaderWidth && m_drag != Drag::Scrub)
        setScrollTime(t - visibleDuration() / 5);
    update(QRect(std::min(oldX, x) - 8, 0, std::abs(x - oldX) + 16, height()));
    update(QRect(0, 0, kHeaderWidth, kRulerHeight)); // playhead timecode
}

void TimelineWidget::selectClips(const QStringList& ids)
{
    m_selection = QSet<QString>(ids.begin(), ids.end());
    update();
    emit selectionChanged();
}

void TimelineWidget::clearSelection()
{
    if (m_selection.isEmpty())
        return;
    m_selection.clear();
    update();
    emit selectionChanged();
}

// ================================================================ painting
void TimelineWidget::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), kBg);
    if (!m_project) {
        p.setPen(QColor(0x6c, 0x6f, 0x76));
        p.drawText(rect(), Qt::AlignCenter, tr("Open a project to edit its timeline"));
        return;
    }

    // Lanes
    for (int i = 0; i < m_rows.size(); ++i) {
        const Row& r = m_rows[i];
        p.fillRect(QRect(kHeaderWidth, r.y, width() - kHeaderWidth, r.h), i % 2 ? kLaneB : kLaneA);
        const Track* t = m_project->timeline()->track(r.trackId);
        if (t && (t->locked || t->hidden || t->muted))
            p.fillRect(QRect(kHeaderWidth, r.y, width() - kHeaderWidth, r.h), QColor(0, 0, 0, 70));
    }

    // Clips
    p.save();
    p.setClipRect(QRect(kHeaderWidth, kRulerHeight, width() - kHeaderWidth, height() - kRulerHeight));
    const bool moving = m_drag == Drag::Move && m_dragActive;
    const bool trimming = (m_drag == Drag::TrimStart || m_drag == Drag::TrimEnd) && m_dragActive;
    QSet<QString> movingIds;
    if (moving)
        for (const QString& id : m_project->timeline()->withLinked(QStringList(m_selection.begin(), m_selection.end())))
            movingIds.insert(id);
    for (const Row& r : m_rows) {
        const Track* t = m_project->timeline()->track(r.trackId);
        if (!t)
            continue;
        for (const Clip& c : t->clips) {
            const QRect rc = clipRect(r, c);
            if (rc.right() < kHeaderWidth || rc.left() > width())
                continue;
            if (trimming && c.id == m_dragClip)
                continue; // drawn as ghost below
            paintClip(p, r, c, moving && movingIds.contains(c.id));
        }
    }
    // Ghosts for the drag in progress
    if (moving) {
        const auto& tracks = m_project->timeline()->tracks();
        const TrackType primaryType = rowFor(m_dragTrack) ? rowFor(m_dragTrack)->type : TrackType::Video;
        QVector<const Row*> sameType;
        for (const Row& r : m_rows)
            if (r.type == primaryType)
                sameType.push_back(&r);
        for (const Track& t : tracks)
            for (const Clip& c : t.clips) {
                if (!movingIds.contains(c.id))
                    continue;
                const Row* row = rowFor(t.id);
                if (row && row->type == primaryType && m_dragRowDelta != 0) {
                    const int idx = int(sameType.indexOf(row)) + m_dragRowDelta;
                    if (idx >= 0 && idx < sameType.size())
                        row = sameType[idx];
                }
                if (row)
                    paintClip(p, *row, c, false, m_dragOffset);
            }
    }
    if (trimming) {
        QString trackId;
        if (const Clip* c = m_project->timeline()->findClip(m_dragClip, &trackId)) {
            Clip g = *c;
            if (m_drag == Drag::TrimStart) {
                const Flicks d = m_dragOffset - g.start;
                g.sourceIn = g.sourceTime(m_dragOffset);
                g.start += d;
                g.duration -= d;
            } else {
                g.duration = m_dragOffset - g.start;
            }
            if (g.duration > 0 && rowFor(trackId))
                paintClip(p, *rowFor(trackId), g, false);
        }
    }
    // Library drop preview
    if (m_dropTime >= 0) {
        if (const Row* r = rowFor(m_dropTrack)) {
            p.setPen(QPen(kSnap, 2));
            p.setBrush(QColor(255, 213, 79, 40));
            p.drawRect(QRect(xFor(m_dropTime), r->y + 2, 80, r->h - 4));
        }
    }
    p.restore();

    paintHeaders(p);
    paintRuler(p);

    // Snap indicator
    if (m_snapLine >= 0) {
        p.setPen(QPen(kSnap, 1, Qt::DashLine));
        const int x = xFor(m_snapLine);
        p.drawLine(x, kRulerHeight, x, height());
    }
    // Playhead
    const int px = xFor(m_playhead);
    if (px >= kHeaderWidth && px <= width()) {
        p.setPen(QPen(kPlayhead, 1.5));
        p.drawLine(px, kRulerHeight - 6, px, height());
        QPainterPath tri;
        tri.moveTo(px - 6, kRulerHeight - 12);
        tri.lineTo(px + 6, kRulerHeight - 12);
        tri.lineTo(px, kRulerHeight - 4);
        tri.closeSubpath();
        p.fillPath(tri, kPlayhead);
    }
}

void TimelineWidget::paintRuler(QPainter& p)
{
    const QRect ruler(kHeaderWidth, 0, width() - kHeaderWidth, kRulerHeight);
    p.fillRect(QRect(0, 0, width(), kRulerHeight), QColor(0x21, 0x22, 0x26));
    p.setPen(QColor(0x30, 0x31, 0x36));
    p.drawLine(0, kRulerHeight - 1, width(), kRulerHeight - 1);

    // Pick a tick step that leaves >= 80 px between labels.
    const Rational fps = m_project->settings().frameRate;
    const double frameSec = 1.0 / fps.toDouble();
    const double steps[] = {frameSec, 5 * frameSec, 10 * frameSec, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800};
    double step = steps[std::size(steps) - 1];
    for (double s : steps)
        if (s * m_pps >= 80) {
            step = s;
            break;
        }
    const double startSec = time::toSeconds(m_scroll);
    const double endSec = startSec + double(ruler.width()) / m_pps;
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    p.setFont(f);
    for (double s = std::floor(startSec / step) * step; s <= endSec + step; s += step) {
        const int x = xFor(time::fromSeconds(s));
        if (x < kHeaderWidth)
            continue;
        p.setPen(QColor(0x5c, 0x5f, 0x66));
        p.drawLine(x, kRulerHeight - 10, x, kRulerHeight - 1);
        // Minor ticks
        for (int k = 1; k < 5; ++k) {
            const int mx = xFor(time::fromSeconds(s + step * k / 5));
            if (mx > kHeaderWidth)
                p.drawLine(mx, kRulerHeight - 5, mx, kRulerHeight - 1);
        }
        p.setPen(QColor(0x9a, 0x9d, 0xa4));
        const QString label = step < 1.0 ? time::toTimecode(time::fromSeconds(s), fps).mid(3)
                                         : time::toDisplayDuration(time::fromSeconds(s));
        p.drawText(x + 4, 2, 120, kRulerHeight - 12, Qt::AlignLeft | Qt::AlignVCenter, label);
    }
    // Corner: playhead timecode
    p.fillRect(QRect(0, 0, kHeaderWidth, kRulerHeight), kHeader);
    p.setPen(QColor(0xff, 0x8a, 0x80));
    QFont mono(QStringLiteral("Consolas"));
    mono.setPointSizeF(font().pointSizeF());
    p.setFont(mono);
    p.drawText(QRect(8, 0, kHeaderWidth - 8, kRulerHeight), Qt::AlignVCenter, time::toTimecode(m_playhead, fps));
    p.setFont(font());
}

void TimelineWidget::paintHeaders(QPainter& p)
{
    for (const Row& r : m_rows) {
        const Track* t = m_project->timeline()->track(r.trackId);
        if (!t)
            continue;
        const QRect h(0, r.y, kHeaderWidth, r.h);
        p.fillRect(h, kHeader);
        p.setPen(QColor(0x15, 0x16, 0x18));
        p.drawLine(h.bottomLeft(), h.bottomRight());
        p.fillRect(QRect(0, r.y, 4, r.h), r.type == TrackType::Video ? QColor(0x3d, 0x8b, 0xfd) : QColor(0x3f, 0xb9, 0x80));
        p.setPen(QColor(0xdc, 0xdd, 0xe0));
        QFont bold = font();
        bold.setBold(true);
        p.setFont(bold);
        p.drawText(QRect(12, r.y, 60, r.h), Qt::AlignVCenter, t->name);
        p.setFont(font());
        // Buttons: [hide|mute] [lock]
        const bool states[2] = {r.type == TrackType::Video ? t->hidden : t->muted, t->locked};
        const QString labels[2] = {r.type == TrackType::Video ? tr("Hide") : tr("Mute"), tr("Lock")};
        for (int b = 0; b < 2; ++b) {
            const QRect br(kHeaderWidth - 82 + b * 40, r.y + (r.h - 20) / 2, 36, 20);
            p.setPen(QColor(0x3a, 0x3c, 0x42));
            p.setBrush(states[b] ? (b == 0 ? QColor(0xc9, 0x7a, 0x2a) : QColor(0x8a, 0x3a, 0x3a)) : QColor(0x2e, 0x30, 0x35));
            p.drawRoundedRect(br, 3, 3);
            p.setPen(states[b] ? Qt::white : QColor(0x9a, 0x9d, 0xa4));
            QFont small = font();
            small.setPointSizeF(small.pointSizeF() * 0.8);
            p.setFont(small);
            p.drawText(br, Qt::AlignCenter, labels[b]);
            p.setFont(font());
        }
    }
}

void TimelineWidget::paintClip(QPainter& p, const Row& row, const Clip& c, bool ghost, Flicks offset)
{
    const MediaItem* m = m_project->findMedia(c.mediaId);
    const QRect r = clipRect(row, c, offset);
    const bool selected = m_selection.contains(c.id);
    const bool generated = c.kind != ClipKind::Media;
    QColor base = generated ? (c.kind == ClipKind::Text         ? QColor(0xb8, 0x6b, 0x1e)
                               : c.kind == ClipKind::Shape      ? QColor(0x1f, 0x8a, 0x86)
                               : c.kind == ClipKind::Adjustment ? QColor(0x6d, 0x3f, 0x9e)
                               : c.kind == ClipKind::Camera     ? QColor(0x8a, 0x7a, 0x2a)
                               : c.kind == ClipKind::Particles  ? QColor(0x9e, 0x3f, 0x7a)
                                                                : QColor(0x5a, 0x5c, 0x63))
                  : m && !m->missing ? clipColour(row.type == TrackType::Audio ? MediaType::Audio : m->type)
                                     : QColor(0x7a, 0x20, 0x20);
    if (!c.enabled)
        base = base.darker(180);
    if (ghost)
        base.setAlpha(70);

    QPainterPath path;
    path.addRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 4, 4);
    p.fillPath(path, base);
    p.save();
    p.setClipPath(path, Qt::IntersectClip);

    // Content: thumbnail strip (video/images) or waveform (audio)
    if (m && !m->missing && !ghost) {
        if (row.type == TrackType::Video && r.width() > 40) {
            const QImage thumb = m_thumbs->cached(*m);
            if (!thumb.isNull()) {
                const int th = r.height() - 16;
                const int tw = std::max(1, thumb.width() * th / std::max(1, thumb.height()));
                p.setOpacity(0.85);
                p.drawImage(QRect(r.left() + 2, r.top() + 14, std::min(tw, r.width() - 4), th), thumb,
                            QRect(0, 0, std::min(thumb.width(), (r.width() - 4) * thumb.height() / std::max(1, th)), thumb.height()));
                p.setOpacity(1.0);
            } else {
                m_thumbs->requestAsync(*m);
            }
        } else if (row.type == TrackType::Audio) {
            if (auto w = m_waves->get(*m)) {
                const int mid = r.top() + 8 + (r.height() - 8) / 2;
                const int amp = (r.height() - 12) / 2;
                p.setPen(QColor(0xb9, 0xf6, 0xca, 200));
                const int x0 = std::max(r.left(), kHeaderWidth);
                const int x1 = std::min(r.right(), width());
                const double peaksPerFlick = double(WaveformData::kPeaksPerSecond) / double(S);
                for (int x = x0; x <= x1; ++x) {
                    const Flicks ta = c.sourceTime(timeAt(x) - offset);
                    const Flicks tb = c.sourceTime(timeAt(x + 1) - offset);
                    int i0 = int(double(std::min(ta, tb)) * peaksPerFlick);
                    int i1 = std::max(i0 + 1, int(double(std::max(ta, tb)) * peaksPerFlick));
                    i0 = std::clamp(i0, 0, w->count());
                    i1 = std::clamp(i1, 0, w->count());
                    float lo = 0, hi = 0;
                    for (int i = i0; i < i1; ++i) {
                        lo = std::min(lo, w->peaks[size_t(2 * i)]);
                        hi = std::max(hi, w->peaks[size_t(2 * i + 1)]);
                    }
                    // Square-root scale: closer to perceived loudness, so quiet
                    // recordings stay readable (as in most editors).
                    // Drawn at the clip's real volume (keyframes and fades).
                    const double g = std::min(2.0, audio::clipGain(c, timeAt(x) - offset));
                    const double shi = std::min(1.0, std::sqrt(double(std::max(0.0f, hi)) * g));
                    const double slo = -std::min(1.0, std::sqrt(double(std::max(0.0f, -lo)) * g));
                    p.drawLine(x, mid - int(shi * amp), x, mid - int(slo * amp));
                }
            }
        }
    }
    // Fades: shaded curve + handles at the top corners (drag to change).
    if (!ghost && row.type == TrackType::Audio && r.width() > 30) {
        const double fin = c.props.value(prop::FadeIn).value, fout = c.props.value(prop::FadeOut).value;
        const int top = r.top() + 14, bottom = r.bottom();
        auto shade = [&](int x0, int x1, bool rising) {
            if (x1 - x0 < 2)
                return;
            QPainterPath curve;
            curve.moveTo(x0, top);
            for (int x = x0; x <= x1; x += 2) {
                double u = double(x - x0) / double(x1 - x0);
                if (!rising)
                    u = 1.0 - u;
                const double s = std::sin(u * 1.5707963267948966);
                curve.lineTo(x, bottom - (bottom - top) * s * s);
            }
            curve.lineTo(x1, top);
            curve.closeSubpath();
            p.fillPath(curve, QColor(0, 0, 0, 110));
            p.setPen(QPen(QColor(255, 255, 255, 170), 1));
            p.drawPath(curve);
        };
        const int xin = xFor(c.start + time::fromSeconds(fin) + offset);
        const int xout = xFor(c.end() - time::fromSeconds(fout) + offset);
        if (fin > 0)
            shade(r.left(), std::min(xin, r.right()), true);
        if (fout > 0)
            shade(std::max(xout, r.left()), r.right(), false);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 220));
        p.drawRect(QRect(std::clamp(xin, r.left(), r.right() - 6), top, 6, 6));
        p.drawRect(QRect(std::clamp(xout - 6, r.left(), r.right() - 6), top, 6, 6));
    }
    // Beat markers on music clips (downbeats taller and brighter).
    if (m && !ghost && row.type == TrackType::Audio && m_beatLookup) {
        if (const BeatInfo* b = m_beatLookup(*m)) {
            const double pxPerBeat = b->beatInterval() > 0 ? double(b->beatInterval()) / double(S) * m_pps / c.speed : 0;
            if (pxPerBeat >= 4.0) {
                const QSet<Flicks> down(b->downbeats.begin(), b->downbeats.end());
                for (Flicks bt : b->beats) {
                    const int x = xFor(c.timelineTime(bt) + offset);
                    if (x <= r.left() || x >= r.right())
                        continue;
                    const bool strong = down.contains(bt);
                    p.setPen(strong ? QColor(0xff, 0xd5, 0x4f, 230) : QColor(0xff, 0xff, 0xff, 90));
                    p.drawLine(x, strong ? r.top() + 14 : r.bottom() - 9, x, r.bottom() - 1);
                }
            }
        }
    }
    // Title bar
    if (r.width() > 24) {
        p.fillRect(QRect(r.left(), r.top(), r.width(), 14), QColor(0, 0, 0, ghost ? 30 : 90));
        p.setPen(ghost ? QColor(255, 255, 255, 120) : QColor(0xf0, 0xf1, 0xf3));
        QFont small = font();
        small.setPointSizeF(small.pointSizeF() * 0.82);
        p.setFont(small);
        QString name = m ? m->displayName() : tr("(removed media)");
        if (c.kind == ClipKind::Text)
            name = tr("T  ") + TextStyle::fromJson(c.content).text.simplified();
        else if (c.kind == ClipKind::Shape)
            name = ShapeStyle::typeName(ShapeStyle::fromJson(c.content).type);
        else if (c.kind == ClipKind::Solid)
            name = tr("Solid Colour");
        else if (c.kind == ClipKind::Adjustment)
            name = tr("Adjustment Layer");
        else if (c.kind == ClipKind::Particles) {
            const QString preset = ParticleStyle::fromJson(c.content).preset;
            name = tr("✦ Particles");
            for (const ParticlePreset& pp : particlePresets())
                if (pp.id == preset)
                    name = QStringLiteral("✦ ") + pp.name;
        } else if (c.kind == ClipKind::Camera)
            name = tr("Camera");
        if (c.hasSpeedRamp())
            name += tr("  [ramp]");
        else if (c.speed != 1.0 || c.reversed)
            name += QStringLiteral("  [%1%2]").arg(c.reversed ? QStringLiteral("◀ ") : QString())
                        .arg(QString::number(c.speed * 100, 'f', 0) + QLatin1Char('%'));
        else if (m && m->missing)
            name = tr("OFFLINE · ") + name;
        if (!c.parentId.isEmpty())
            name = QStringLiteral("↳ ") + name;
        p.drawText(QRect(r.left() + 5, r.top(), r.width() - 8, 14), Qt::AlignVCenter,
                   QFontMetrics(small).elidedText(name, Qt::ElideRight, r.width() - 8));
        p.setFont(font());
    }
    // Transition markers (triangles at the clip edges) and "fx" badge.
    if (!ghost && r.width() > 16) {
        const LayerLook look = LayerLook::fromJson(c.look);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 150));
        if (look.in.active()) {
            const int w = std::max(6, std::min(r.width() / 2, xFor(c.start + look.in.duration) - xFor(c.start)));
            const QPointF tri[3] = {{double(r.left()), double(r.bottom())}, {double(r.left() + w), double(r.bottom())},
                                    {double(r.left()), double(r.top() + 14)}};
            p.drawPolygon(tri, 3);
        }
        if (look.out.active()) {
            const int w = std::max(6, std::min(r.width() / 2, xFor(c.end()) - xFor(c.end() - look.out.duration)));
            const QPointF tri[3] = {{double(r.right()), double(r.bottom())}, {double(r.right() - w), double(r.bottom())},
                                    {double(r.right()), double(r.top() + 14)}};
            p.drawPolygon(tri, 3);
        }
        if (!look.effects.isEmpty() || !look.masks.isEmpty()) {
            const QRect badge(r.right() - 22, r.top() + 1, 20, 12);
            p.setBrush(QColor(0x9c, 0x27, 0xb0));
            p.drawRoundedRect(badge, 3, 3);
            p.setPen(Qt::white);
            QFont f = font();
            f.setPointSizeF(f.pointSizeF() * 0.7);
            f.setBold(true);
            p.setFont(f);
            p.drawText(badge, Qt::AlignCenter, QStringLiteral("fx"));
            p.setFont(font());
        }
    }

    // Keyframe markers (all animated properties) along the bottom edge.
    if (!ghost && r.width() > 6) {
        QSet<Flicks> times;
        for (const Property& pr : c.props)
            for (const Keyframe& k : pr.keys)
                times.insert(k.time);
        p.setPen(Qt::NoPen);
        p.setBrush(selected ? QColor(0xff, 0xd5, 0x4f) : QColor(0xff, 0xa7, 0x26, 200));
        for (Flicks kt : times) {
            const int x = xFor(c.timelineTime(kt) + offset);
            if (x < r.left() || x > r.right())
                continue;
            const int y = r.bottom() - 5;
            const QPointF pts[4] = {{double(x), y - 4.0}, {x + 4.0, double(y)}, {double(x), y + 4.0}, {x - 4.0, double(y)}};
            p.drawPolygon(pts, 4);
        }
    }
    p.restore();

    if (selected && !ghost) {
        p.setPen(QPen(Qt::white, 2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    } else {
        p.setPen(QPen(base.lighter(140), 1));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    }
}

// =================================================================== mouse
void TimelineWidget::mousePressEvent(QMouseEvent* e)
{
    if (!m_project || e->button() != Qt::LeftButton)
        return;
    m_pressPos = e->pos();
    m_dragActive = false;

    if (e->pos().y() < kRulerHeight && e->pos().x() >= kHeaderWidth) {
        m_drag = Drag::Scrub;
        emit seekRequested(frameRound(timeAt(e->pos().x())));
        return;
    }
    if (e->pos().x() < kHeaderWidth) {
        if (const Row* r = rowAt(e->pos().y())) {
            for (int b = 0; b < 2; ++b) {
                const QRect br(kHeaderWidth - 82 + b * 40, r->y + (r->h - 20) / 2, 36, 20);
                if (br.contains(e->pos())) {
                    toggleTrackState(r->trackId, b);
                    return;
                }
            }
        }
        return;
    }
    const Hit h = hitTest(e->pos());
    if (h.clipId.isEmpty()) {
        if (!(e->modifiers() & Qt::ControlModifier))
            clearSelection();
        m_drag = Drag::None;
        return;
    }
    if (e->modifiers() & Qt::ControlModifier) {
        if (m_selection.contains(h.clipId))
            m_selection.remove(h.clipId);
        else
            m_selection.insert(h.clipId);
        update();
        emit selectionChanged();
        m_drag = Drag::None;
        return;
    }
    if (!m_selection.contains(h.clipId))
        selectClips({h.clipId});
    const Track* t = m_project->timeline()->track(h.trackId);
    if (t && t->locked) {
        m_drag = Drag::None;
        return;
    }
    m_dragClip = h.clipId;
    m_dragTrack = h.trackId;
    m_dragOffset = 0;
    m_dragRowDelta = 0;
    m_drag = h.zone == Hit::StartEdge ? Drag::TrimStart
             : h.zone == Hit::EndEdge ? Drag::TrimEnd
             : h.zone == Hit::FadeIn  ? Drag::FadeIn
             : h.zone == Hit::FadeOut ? Drag::FadeOut
                                      : Drag::Move;
    if (m_drag == Drag::FadeIn || m_drag == Drag::FadeOut)
        m_project->undoStack()->breakMerge(); // each fade drag is its own undo step
    if (m_drag != Drag::Move)
        selectClips({h.clipId});
}

void TimelineWidget::mouseMoveEvent(QMouseEvent* e)
{
    if (!m_project)
        return;
    if (m_drag == Drag::None) {
        const Hit h = hitTest(e->pos());
        setCursor(h.zone == Hit::StartEdge || h.zone == Hit::EndEdge ? Qt::SizeHorCursor
                  : h.zone == Hit::FadeIn || h.zone == Hit::FadeOut  ? Qt::SplitHCursor
                                                                     : Qt::ArrowCursor);
        setToolTip(h.zone == Hit::FadeIn ? tr("Drag to fade in") : h.zone == Hit::FadeOut ? tr("Drag to fade out") : QString());
        return;
    }
    if (m_drag == Drag::Scrub) {
        emit seekRequested(frameRound(std::max<Flicks>(0, timeAt(e->pos().x()))));
        return;
    }
    if (!m_dragActive && (e->pos() - m_pressPos).manhattanLength() < 4)
        return;
    m_dragActive = true;
    const Clip* c = m_project->timeline()->findClip(m_dragClip);
    if (!c) {
        m_drag = Drag::None;
        return;
    }

    if (m_drag == Drag::FadeIn || m_drag == Drag::FadeOut) {
        const bool in = m_drag == Drag::FadeIn;
        const double other = c->props.value(in ? prop::FadeOut : prop::FadeIn).value;
        const double len = time::toSeconds(c->duration);
        const Flicks t = frameRound(timeAt(e->pos().x()));
        double sec = in ? time::toSeconds(t - c->start) : time::toSeconds(c->end() - t);
        sec = std::clamp(sec, 0.0, std::max(0.0, len - other));
        timeline_ops::setProperty(*m_project, m_dragClip, in ? prop::FadeIn : prop::FadeOut, c->start,
                                  std::round(sec * 100.0) / 100.0, true);
        return;
    }
    if (m_drag == Drag::Move) {
        const QStringList moving = m_project->timeline()->withLinked(QStringList(m_selection.begin(), m_selection.end()));
        Flicks delta = frameRound(c->start + (timeAt(e->pos().x()) - timeAt(m_pressPos.x()))) - c->start;
        // Snap the clip's start or end, whichever is closer to a snap point.
        bool s1 = false, s2 = false;
        const Flicks a = snapped(c->start + delta, moving, &s1);
        const Flicks b = snapped(c->end() + delta, moving, &s2);
        m_snapLine = -1;
        if (s1 && (!s2 || std::abs(a - (c->start + delta)) <= std::abs(b - (c->end() + delta)))) {
            delta = a - c->start;
            m_snapLine = a;
        } else if (s2) {
            delta = b - c->end();
            m_snapLine = b;
        }
        // Earliest selected clip can't go before 0.
        for (const QString& id : moving)
            if (const Clip* mc = m_project->timeline()->findClip(id))
                delta = std::max(delta, -mc->start);
        m_dragOffset = delta;

        // Track change (same type only)
        const Row* from = rowFor(m_dragTrack);
        const Row* over = rowAt(e->pos().y());
        m_dragRowDelta = 0;
        if (from && over && over->type == from->type) {
            QVector<const Row*> same;
            for (const Row& r : m_rows)
                if (r.type == from->type)
                    same.push_back(&r);
            int rowDelta = int(same.indexOf(over) - same.indexOf(from));
            // Every moved clip of this type must land on an existing track.
            for (const QString& id : moving) {
                QString tid;
                if (m_project->timeline()->findClip(id, &tid)) {
                    const Row* r = rowFor(tid);
                    if (r && r->type == from->type) {
                        const int idx = int(same.indexOf(r)) + rowDelta;
                        if (idx < 0 || idx >= same.size())
                            rowDelta = 0;
                    }
                }
            }
            m_dragRowDelta = rowDelta;
        }
    } else {
        const Flicks raw = frameRound(timeAt(e->pos().x()));
        bool didSnap = false;
        const Flicks t = snapped(raw, {m_dragClip}, &didSnap);
        m_snapLine = didSnap ? t : -1;
        // Show the clamped result exactly as the edit will apply it.
        QString trackId;
        m_project->timeline()->findClip(m_dragClip, &trackId);
        QVector<Clip> probe = m_project->timeline()->track(trackId)->clips;
        const MediaItem* media = m_project->findMedia(c->mediaId);
        const Flicks mediaLen = media && media->type != MediaType::Image && media->type != MediaType::Vector
                                    ? media->info.duration
                                    : 0;
        m_dragOffset = edit::trim(probe, m_dragClip, m_drag == Drag::TrimStart ? edit::Edge::Start : edit::Edge::End, t,
                                  mediaLen, time::frameDuration(m_project->settings().frameRate),
                                  e->modifiers() & Qt::ControlModifier);
    }
    update();
}

void TimelineWidget::mouseReleaseEvent(QMouseEvent* e)
{
    if (!m_project)
        return;
    if (m_drag == Drag::FadeIn || m_drag == Drag::FadeOut)
        m_project->undoStack()->breakMerge();
    if (m_dragActive) {
        if (m_drag == Drag::Move)
            finishMove();
        else if (m_drag == Drag::TrimStart || m_drag == Drag::TrimEnd) {
            const bool ripple = e->modifiers() & Qt::ControlModifier;
            timeline_ops::trimClip(*m_project, m_dragClip,
                                   m_drag == Drag::TrimStart ? edit::Edge::Start : edit::Edge::End, m_dragOffset, ripple);
        }
    }
    m_drag = Drag::None;
    m_dragActive = false;
    m_snapLine = -1;
    update();
}

void TimelineWidget::finishMove()
{
    QHash<QString, QString> trackMap;
    if (m_dragRowDelta != 0) {
        const Row* from = rowFor(m_dragTrack);
        QVector<const Row*> same;
        for (const Row& r : m_rows)
            if (r.type == from->type)
                same.push_back(&r);
        const QStringList moving = m_project->timeline()->withLinked(QStringList(m_selection.begin(), m_selection.end()));
        for (const QString& id : moving) {
            QString tid;
            if (!m_project->timeline()->findClip(id, &tid))
                continue;
            const Row* r = rowFor(tid);
            if (r && r->type == from->type && !trackMap.contains(tid))
                trackMap.insert(tid, same[int(same.indexOf(r)) + m_dragRowDelta]->trackId);
        }
    }
    if (m_dragOffset != 0 || !trackMap.isEmpty())
        timeline_ops::moveClips(*m_project, QStringList(m_selection.begin(), m_selection.end()), m_dragOffset, trackMap);
}

void TimelineWidget::mouseDoubleClickEvent(QMouseEvent* e)
{
    const Hit h = hitTest(e->pos());
    if (!h.clipId.isEmpty())
        if (const Clip* c = m_project->timeline()->findClip(h.clipId))
            emit seekRequested(c->start);
}

void TimelineWidget::wheelEvent(QWheelEvent* e)
{
    const int dy = e->angleDelta().y() != 0 ? e->angleDelta().y() : e->angleDelta().x();
    if (e->modifiers() & Qt::ControlModifier) {
        setPixelsPerSecond(m_pps * (dy > 0 ? 1.25 : 0.8), int(e->position().x()));
    } else {
        setScrollTime(m_scroll - time::fromSeconds(double(dy) / 120.0 * 60.0 / m_pps));
    }
    e->accept();
}

// ========================================================== tracks / menus
void TimelineWidget::toggleTrackState(const QString& trackId, int which)
{
    const Track* t = m_project->timeline()->track(trackId);
    if (!t)
        return;
    bool muted = t->muted, hidden = t->hidden, locked = t->locked;
    if (which == 1)
        locked = !locked;
    else if (t->type == TrackType::Video)
        hidden = !hidden;
    else
        muted = !muted;
    m_project->undoStack()->push(std::make_unique<TrackStateCommand>(m_project->timeline(), trackId, muted, hidden, locked));
}

void TimelineWidget::addTrack(TrackType type)
{
    Timeline* tl = m_project->timeline();
    const int count = int(tl->trackIds(type).size());
    Track t;
    t.id = Timeline::newId();
    t.type = type;
    t.name = (type == TrackType::Video ? QStringLiteral("V%1") : QStringLiteral("A%1")).arg(count + 1);
    int index = 0;
    for (int i = 0; i < tl->tracks().size(); ++i)
        if (tl->tracks()[i].type == type)
            index = i + 1;
    if (type == TrackType::Audio && count == 0)
        index = int(tl->tracks().size());
    m_project->undoStack()->push(std::make_unique<AddTrackCommand>(tl, index, t));
}

void TimelineWidget::deleteTrack(const QString& trackId)
{
    Timeline* tl = m_project->timeline();
    const Track* t = tl->track(trackId);
    if (!t)
        return;
    if (tl->trackIds(t->type).size() <= 1) {
        QMessageBox::information(this, tr("Delete Track"), tr("The timeline needs at least one track of each type."));
        return;
    }
    if (!t->clips.isEmpty() &&
        QMessageBox::question(this, tr("Delete Track"),
                              tr("Track %1 contains %n clip(s). Delete it anyway? (You can undo this.)", nullptr,
                                 int(t->clips.size()))
                                  .arg(t->name)) != QMessageBox::Yes)
        return;
    m_project->undoStack()->push(std::make_unique<RemoveTrackCommand>(tl, trackId));
}

void TimelineWidget::contextMenuEvent(QContextMenuEvent* e)
{
    if (!m_project)
        return;
    QMenu menu(this);
    const Hit h = hitTest(e->pos());
    const Row* row = rowAt(e->pos().y());
    if (!h.clipId.isEmpty()) {
        if (!m_selection.contains(h.clipId))
            selectClips({h.clipId});
        const QStringList sel = selectedClips();
        menu.addAction(tr("Split at Playhead\tS"), this, [this, sel] { timeline_ops::splitAt(*m_project, sel, m_playhead); });
        menu.addAction(tr("Delete\tDel"), this, [this, sel] { timeline_ops::deleteClips(*m_project, sel, false); });
        menu.addAction(tr("Ripple Delete\tShift+Del"), this, [this, sel] { timeline_ops::deleteClips(*m_project, sel, true); });
        menu.addSeparator();
        const Clip* c = m_project->timeline()->findClip(h.clipId);
        const bool enabled = c && c->enabled;
        menu.addAction(enabled ? tr("Disable Clip") : tr("Enable Clip"), this, [this, sel, enabled] {
            const Timeline& tl = *m_project->timeline();
            const QStringList ids = tl.withLinked(sel);
            const edit::ClipLists before = timeline_ops::capture(tl);
            edit::ClipLists after = before;
            for (auto& list : after)
                for (Clip& c : list)
                    if (ids.contains(c.id))
                        c.enabled = !enabled;
            m_project->undoStack()->push(std::make_unique<EditClipsCommand>(
                m_project->timeline(), enabled ? tr("Disable Clip") : tr("Enable Clip"), before, after));
        });
    } else if (row && e->pos().x() < kHeaderWidth) {
        const QString id = row->trackId;
        menu.addAction(tr("Add Video Track"), this, [this] { addTrack(TrackType::Video); });
        menu.addAction(tr("Add Audio Track"), this, [this] { addTrack(TrackType::Audio); });
        menu.addSeparator();
        if (row->type == TrackType::Audio)
            menu.addAction(tr("Track Sound (volume, pan, EQ)…"), this, [this, id] { emit trackSoundRequested(id); });
        menu.addAction(tr("Delete Track"), this, [this, id] { deleteTrack(id); });
    } else {
        menu.addAction(tr("Add Video Track"), this, [this] { addTrack(TrackType::Video); });
        menu.addAction(tr("Add Audio Track"), this, [this] { addTrack(TrackType::Audio); });
    }
    menu.exec(e->globalPos());
}

// ============================================================= drag & drop
void TimelineWidget::dragEnterEvent(QDragEnterEvent* e)
{
    if (m_project && (!mediaIdsFromMime(e->mimeData()).isEmpty() ||
                      e->mimeData()->hasFormat(QString::fromLatin1(kEffectMimeType))))
        e->acceptProposedAction();
}

void TimelineWidget::dragMoveEvent(QDragMoveEvent* e)
{
    if (e->mimeData()->hasFormat(QString::fromLatin1(kEffectMimeType))) {
        // Effects/transitions are dropped onto an existing clip.
        const Hit h = hitTest(e->position().toPoint());
        if (h.clipId.isEmpty()) {
            e->ignore();
        } else {
            e->acceptProposedAction();
            if (!m_selection.contains(h.clipId))
                selectClips({h.clipId});
        }
        return;
    }
    const Row* r = rowAt(int(e->position().y()));
    if (!m_project || !r || e->position().x() < kHeaderWidth) {
        m_dropTime = -1;
        update();
        e->ignore();
        return;
    }
    m_dropTrack = r->trackId;
    m_dropTime = snapped(frameRound(timeAt(int(e->position().x()))), {});
    e->acceptProposedAction();
    update();
}

void TimelineWidget::dragLeaveEvent(QDragLeaveEvent*)
{
    m_dropTime = -1;
    update();
}

void TimelineWidget::dropEvent(QDropEvent* e)
{
    if (e->mimeData()->hasFormat(QString::fromLatin1(kEffectMimeType))) {
        const Hit h = hitTest(e->position().toPoint());
        const QString key = QString::fromUtf8(e->mimeData()->data(QString::fromLatin1(kEffectMimeType)));
        if (!h.clipId.isEmpty() && m_project) {
            const Clip* c = m_project->timeline()->findClip(h.clipId);
            const bool nearEnd = c && timeAt(int(e->position().x())) > c->start + c->duration / 2;
            e->acceptProposedAction();
            emit effectDropped(h.clipId, key.section(':', 0, 0), key.section(':', 1), nearEnd);
        }
        return;
    }
    const QStringList ids = mediaIdsFromMime(e->mimeData());
    const Row* r = rowFor(m_dropTrack);
    const Flicks at = m_dropTime;
    m_dropTime = -1;
    update();
    if (!m_project || ids.isEmpty() || !r || at < 0)
        return;
    e->acceptProposedAction();
    const Timeline* tl = m_project->timeline();
    const QString video = r->type == TrackType::Video ? r->trackId : tl->trackIds(TrackType::Video).value(0);
    const QString audio = r->type == TrackType::Audio ? r->trackId : tl->trackIds(TrackType::Audio).value(0);
    Flicks t = at;
    QStringList created;
    for (const QString& id : ids) {
        const QStringList c = timeline_ops::addMedia(*m_project, id, video, audio, t, 5 * S);
        created << c;
        if (!c.isEmpty())
            if (const Clip* clip = tl->findClip(c.first()))
                t = clip->end(); // several files are placed one after another
    }
    if (!created.isEmpty())
        selectClips(created);
}

} // namespace mf
