#include "Timeline.h"

#include <QSet>
#include <QUuid>

#include <algorithm>
#include <limits>

namespace mf {

Timeline::Timeline(QObject* parent) : QObject(parent) {}

QString Timeline::newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QVector<Track> Timeline::defaultTracks()
{
    QVector<Track> t;
    auto make = [](TrackType type, const QString& name) {
        Track tr;
        tr.id = newId();
        tr.type = type;
        tr.name = name;
        return tr;
    };
    t << make(TrackType::Video, QStringLiteral("V1")) << make(TrackType::Video, QStringLiteral("V2"))
      << make(TrackType::Audio, QStringLiteral("A1")) << make(TrackType::Audio, QStringLiteral("A2"));
    return t;
}

int Timeline::trackIndex(const QString& trackId) const
{
    for (int i = 0; i < m_tracks.size(); ++i)
        if (m_tracks[i].id == trackId)
            return i;
    return -1;
}

const Track* Timeline::track(const QString& trackId) const
{
    const int i = trackIndex(trackId);
    return i >= 0 ? &m_tracks[i] : nullptr;
}

const Clip* Timeline::findClip(const QString& clipId, QString* trackId) const
{
    for (const Track& t : m_tracks)
        for (const Clip& c : t.clips)
            if (c.id == clipId) {
                if (trackId)
                    *trackId = t.id;
                return &c;
            }
    return nullptr;
}

QStringList Timeline::trackIds(TrackType type) const
{
    QStringList ids;
    for (const Track& t : m_tracks)
        if (t.type == type)
            ids << t.id;
    return ids;
}

Flicks Timeline::duration() const
{
    Flicks d = 0;
    for (const Track& t : m_tracks)
        if (!t.clips.isEmpty())
            d = std::max(d, t.clips.last().end());
    return d;
}

TimelineSnapshot Timeline::snapshot() const
{
    return {m_tracks, m_revision, duration()};
}

QStringList Timeline::withLinked(const QStringList& clipIds) const
{
    QSet<QString> links;
    QSet<QString> ids(clipIds.begin(), clipIds.end());
    for (const Track& t : m_tracks)
        for (const Clip& c : t.clips)
            if (ids.contains(c.id) && !c.linkId.isEmpty())
                links.insert(c.linkId);
    QStringList out = clipIds;
    for (const Track& t : m_tracks)
        for (const Clip& c : t.clips)
            if (!c.linkId.isEmpty() && links.contains(c.linkId) && !ids.contains(c.id))
                out << c.id;
    return out;
}

void Timeline::setTracks(const QVector<Track>& tracks)
{
    m_tracks = tracks;
    touch();
}

void Timeline::insertTrack(int index, const Track& track)
{
    m_tracks.insert(std::clamp(index, 0, int(m_tracks.size())), track);
    touch();
}

Track Timeline::takeTrack(int index)
{
    Track t = m_tracks.takeAt(index);
    touch();
    return t;
}

void Timeline::replaceTrackClips(const QString& trackId, const QVector<Clip>& clips)
{
    const int i = trackIndex(trackId);
    if (i < 0)
        return;
    m_tracks[i].clips = clips;
    touch();
}

void Timeline::setTrackState(const QString& trackId, bool muted, bool hidden, bool locked)
{
    const int i = trackIndex(trackId);
    if (i < 0)
        return;
    m_tracks[i].muted = muted;
    m_tracks[i].hidden = hidden;
    m_tracks[i].locked = locked;
    touch();
}

void Timeline::setTrackName(const QString& trackId, const QString& name)
{
    const int i = trackIndex(trackId);
    if (i < 0)
        return;
    m_tracks[i].name = name;
    touch();
}

void Timeline::touch()
{
    ++m_revision;
    emit changed();
}

// ========================================================================
// ---------------------------------------------------------------- speed ramps
Flicks Clip::rampSourceTime(Flicks t) const
{
    return time::fromSeconds(props.value(prop::TimeRemap).valueAt(t - start));
}

double Clip::speedAt(Flicks t) const
{
    if (!hasSpeedRamp())
        return reversed ? -speed : speed;
    const Flicks h = kFlicksPerSecond / 100;
    const Property& p = props.value(prop::TimeRemap);
    const Flicks local = std::clamp<Flicks>(t - start, h, std::max<Flicks>(h, duration - h));
    return (p.valueAt(local + h) - p.valueAt(local - h)) / (2.0 * time::toSeconds(h));
}

Flicks Clip::rampSourceSpan() const
{
    const Property& p = props.value(prop::TimeRemap);
    double lo = 1e300, hi = -1e300;
    for (int i = 0; i <= 64; ++i) {
        const double v = p.valueAt(Flicks(double(duration) * i / 64.0));
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    return time::fromSeconds(std::max(0.0, hi - lo));
}

Flicks Clip::rampTimelineTime(Flicks st) const
{
    // First time the (normally increasing) remap curve reaches st.
    const Property& p = props.value(prop::TimeRemap);
    const double target = time::toSeconds(st);
    constexpr int kSteps = 256;
    double prev = p.valueAt(0);
    if (prev >= target)
        return start;
    for (int i = 1; i <= kSteps; ++i) {
        const Flicks t1 = Flicks(double(duration) * i / kSteps);
        const double v = p.valueAt(t1);
        if (v >= target) {
            Flicks a = Flicks(double(duration) * (i - 1) / kSteps), b = t1;
            for (int k = 0; k < 40 && b - a > 1; ++k) {
                const Flicks m = a + (b - a) / 2;
                (p.valueAt(m) >= target ? b : a) = m;
            }
            return start + b;
        }
        prev = v;
    }
    return start + duration;
}

void Clip::shiftRampKeys(Flicks delta)
{
    auto it = props.find(prop::TimeRemap);
    if (it == props.end() || delta == 0)
        return;
    for (Keyframe& k : it->keys)
        k.time -= delta;
}

namespace edit {

namespace {
void sortClips(QVector<Clip>& clips)
{
    std::sort(clips.begin(), clips.end(), [](const Clip& a, const Clip& b) { return a.start < b.start; });
}
} // namespace

void overwrite(QVector<Clip>& clips, const Clip& clip)
{
    const Flicks s = clip.start;
    const Flicks e = clip.end();
    QVector<Clip> out;
    out.reserve(clips.size() + 2);
    for (const Clip& c : clips) {
        if (c.id == clip.id)
            continue;
        if (c.end() <= s || c.start >= e) {
            out.push_back(c); // untouched
            continue;
        }
        // Left remainder
        if (c.start < s) {
            Clip left = c;
            left.duration = s - c.start;
            out.push_back(left);
        }
        // Right remainder (new id if the clip was split in two)
        if (c.end() > e) {
            Clip right = c;
            right.start = e;
            right.sourceIn = c.sourceTime(e);
            right.shiftRampKeys(e - c.start);
            right.duration = c.end() - e;
            if (c.start < s) {
                right.id = Timeline::newId();
                right.linkId.clear(); // the linked partner was not split identically
            }
            out.push_back(right);
        }
    }
    out.push_back(clip);
    sortClips(out);
    clips = out;
}

void remove(ClipLists& lists, const QStringList& clipIds, bool ripple)
{
    const QSet<QString> ids(clipIds.begin(), clipIds.end());
    for (auto it = lists.begin(); it != lists.end(); ++it) {
        QVector<Clip>& clips = it.value();
        // Removed ranges on this track, processed right-to-left for ripple.
        QVector<std::pair<Flicks, Flicks>> removed;
        QVector<Clip> kept;
        for (const Clip& c : clips) {
            if (ids.contains(c.id))
                removed.push_back({c.start, c.duration});
            else
                kept.push_back(c);
        }
        if (ripple) {
            for (auto r = removed.crbegin(); r != removed.crend(); ++r)
                for (Clip& c : kept)
                    if (c.start >= r->first)
                        c.start -= r->second;
        }
        clips = kept;
    }
}

QStringList split(ClipLists& lists, const QStringList& clipIds, Flicks at)
{
    const QSet<QString> ids(clipIds.begin(), clipIds.end());
    QHash<QString, QString> newLinks; // old linkId -> link id for right halves
    QStringList created;
    for (auto it = lists.begin(); it != lists.end(); ++it) {
        QVector<Clip> out;
        for (const Clip& c : it.value()) {
            if (!ids.contains(c.id) || at <= c.start || at >= c.end()) {
                out.push_back(c);
                continue;
            }
            Clip left = c;
            left.duration = at - c.start;
            Clip right = c;
            right.id = Timeline::newId();
            right.start = at;
            right.sourceIn = c.sourceTime(at);
            right.shiftRampKeys(at - c.start);
            right.duration = c.end() - at;
            if (!c.linkId.isEmpty()) {
                if (!newLinks.contains(c.linkId))
                    newLinks.insert(c.linkId, Timeline::newId());
                right.linkId = newLinks.value(c.linkId);
            }
            out.push_back(left);
            out.push_back(right);
            created << right.id;
        }
        it.value() = out;
    }
    return created;
}

void move(ClipLists& lists, const QStringList& clipIds, Flicks delta, const QHash<QString, QString>& trackMap)
{
    const QSet<QString> ids(clipIds.begin(), clipIds.end());
    // Never move anything before time 0.
    for (auto it = lists.cbegin(); it != lists.cend(); ++it)
        for (const Clip& c : it.value())
            if (ids.contains(c.id))
                delta = std::max(delta, -c.start);

    QVector<std::pair<QString, Clip>> moving; // target track, clip
    for (auto it = lists.begin(); it != lists.end(); ++it) {
        QVector<Clip> kept;
        for (const Clip& c : it.value()) {
            if (ids.contains(c.id)) {
                Clip m = c;
                m.start += delta;
                moving.push_back({trackMap.value(it.key(), it.key()), m});
            } else {
                kept.push_back(c);
            }
        }
        it.value() = kept;
    }
    for (const auto& [trackId, clip] : moving)
        overwrite(lists[trackId], clip);
}

Flicks trim(QVector<Clip>& clips, const QString& clipId, Edge edge, Flicks t, Flicks mediaDuration,
            Flicks minDuration, bool ripple)
{
    int idx = -1;
    for (int i = 0; i < clips.size(); ++i)
        if (clips[i].id == clipId)
            idx = i;
    if (idx < 0)
        return t;
    Clip& c = clips[idx];
    minDuration = std::max<Flicks>(1, minDuration);

    const double speed = c.speed > 0 ? c.speed : 1.0;
    if (edge == Edge::Start) {
        // Moving the start left reveals earlier source (later when reversed);
        // it can't go past the media's first (last) frame.
        Flicks lo = std::numeric_limits<Flicks>::min() / 4; // images: unlimited
        if (mediaDuration > 0) {
            const Flicks room = c.reversed ? mediaDuration - c.sourceIn : c.sourceIn;
            lo = c.start - Flicks(double(std::max<Flicks>(0, room)) / speed);
        }
        lo = std::max<Flicks>(lo, 0);
        if (idx > 0)
            lo = std::max(lo, clips[idx - 1].end());
        const Flicks hi = c.end() - minDuration;
        t = std::clamp(t, lo, hi);
        const Flicks d = t - c.start;
        c.sourceIn = c.sourceTime(t);
        c.shiftRampKeys(d);
        c.start += d;
        c.duration -= d;
        return t;
    }

    Flicks hi = std::numeric_limits<Flicks>::max() / 4;
    if (mediaDuration > 0) {
        const Flicks room = c.reversed ? c.sourceIn : mediaDuration - c.sourceIn;
        hi = c.start + Flicks(double(std::max<Flicks>(0, room)) / speed);
    }
    if (!ripple && idx + 1 < clips.size())
        hi = std::min(hi, clips[idx + 1].start);
    const Flicks lo = c.start + minDuration;
    t = std::clamp(t, lo, std::max(lo, hi));
    const Flicks change = t - c.end();
    c.duration += change;
    if (ripple)
        for (int i = idx + 1; i < clips.size(); ++i)
            clips[i].start += change;
    return t;
}

void setSpeed(QVector<Clip>& clips, const QString& clipId, double speed, Flicks frame)
{
    speed = std::clamp(speed, 0.1, 10.0);
    for (int i = 0; i < clips.size(); ++i) {
        Clip& c = clips[i];
        if (c.id != clipId)
            continue;
        const Flicks span = c.sourceSpan();
        Flicks dur = Flicks(double(span) / speed);
        if (frame > 0)
            dur = std::max(frame, Flicks(std::llround(double(dur) / double(frame))) * frame);
        if (i + 1 < clips.size())
            dur = std::min(dur, clips[i + 1].start - c.start); // never overwrite the next clip
        c.speed = speed;
        c.duration = std::max<Flicks>(1, dur);
        return;
    }
}

void setReversed(QVector<Clip>& clips, const QString& clipId, bool reversed)
{
    for (Clip& c : clips) {
        if (c.id != clipId || c.reversed == reversed)
            continue;
        // Keep the same source range: the first frame becomes the other end.
        const Flicks span = c.sourceSpan();
        c.sourceIn = reversed ? c.sourceIn + span : c.sourceIn - span;
        c.reversed = reversed;
    }
}

Flicks snap(Flicks t, const QVector<Flicks>& points, Flicks tolerance, bool* snapped)
{
    Flicks best = t;
    Flicks bestDist = tolerance + 1;
    for (Flicks p : points) {
        const Flicks d = p > t ? p - t : t - p;
        if (d <= tolerance && d < bestDist) {
            best = p;
            bestDist = d;
        }
    }
    if (snapped)
        *snapped = bestDist <= tolerance;
    return best;
}

QVector<Flicks> snapPoints(const QVector<Track>& tracks, Flicks playhead, const QStringList& excludeClipIds)
{
    const QSet<QString> ex(excludeClipIds.begin(), excludeClipIds.end());
    QVector<Flicks> pts{0, playhead};
    for (const Track& t : tracks)
        for (const Clip& c : t.clips)
            if (!ex.contains(c.id))
                pts << c.start << c.end();
    return pts;
}

} // namespace edit
} // namespace mf
