#include "PathEditing.h"

#include "LayerOps.h"
#include "MotionPath.h"
#include "Project.h"
#include "TimelineCommands.h"

#include <QLineF>

#include <cmath>

namespace mf::path_edit {

bool layerSpace(const RenderContext& ctx, const QString& clipId, Flicks t, LayerSpace& out)
{
    for (const LayerState& L : evaluateLayers(ctx, t))
        if (L.clip->id == clipId) {
            out.world = L.world;
            bool ok = false;
            const QTransform localInv = localTransform(*L.clip, t).inverted(&ok);
            out.parent = ok ? localInv * L.world : L.world;
            return true;
        }
    return false;
}

QTransform maskTransform(const Clip& c, const QString& uid, Flicks t)
{
    QTransform m;
    m.translate(c.value(maskPropertyName(uid, QStringLiteral("x")), t),
                c.value(maskPropertyName(uid, QStringLiteral("y")), t));
    m.rotate(c.value(maskPropertyName(uid, QStringLiteral("rotation")), t));
    return m;
}

FrameView::EditOverlay buildOverlay(const Clip& clip, const LayerSpace& space, Flicks t)
{
    using H = FrameView::EditHandle;
    FrameView::EditOverlay o;
    // Motion path
    const QVector<PathKey> keys = motionPathKeys(clip);
    if (keys.size() >= 2) {
        o.paths.push_back(space.parent.map(QPolygonF(samplePath(clip))));
        const bool curve = hasMotionPath(clip);
        for (int i = 0; i < keys.size(); ++i) {
            const QPointF p = space.parent.map(keys[i].pos);
            o.handles.push_back({kKeyBase + i, H::Kind::Key, p, p});
            if (!curve)
                continue;
            if (i + 1 < keys.size() && !keys[i].out.isNull())
                o.handles.push_back({kOutBase + i, H::Kind::Tangent, space.parent.map(keys[i].pos + keys[i].out), p});
            if (i > 0 && !keys[i].in.isNull())
                o.handles.push_back({kInBase + i, H::Kind::Tangent, space.parent.map(keys[i].pos + keys[i].in), p});
        }
    }
    // Path masks
    const LayerLook look = LayerLook::fromJson(clip.look);
    for (int m = 0; m < look.masks.size(); ++m) {
        const MaskRef& mask = look.masks[m];
        if (mask.shape != MaskRef::Shape::Path || mask.points.isEmpty())
            continue;
        const QTransform T = maskTransform(clip, mask.uid, t) * space.world;
        if (mask.points.size() >= 2)
            for (const QPolygonF& poly : T.map(maskPointsPath(mask.points)).toSubpathPolygons())
                o.paths.push_back(poly);
        for (int i = 0; i < mask.points.size(); ++i) {
            const MaskPoint& pt = mask.points[i];
            const QPointF p = T.map(pt.p);
            const int base = kMaskBase + m * 1000 + i * 3;
            o.handles.push_back({base, H::Kind::Point, p, p});
            if (!pt.in.isNull())
                o.handles.push_back({base + 1, H::Kind::Tangent, T.map(pt.p + pt.in), p});
            if (!pt.out.isNull())
                o.handles.push_back({base + 2, H::Kind::Tangent, T.map(pt.p + pt.out), p});
        }
    }
    return o;
}

namespace {

bool editMaskPoints(Project& project, const QString& clipId, const QString& uid, const QString& text,
                    const QString& mergeKey, const std::function<void(QVector<MaskPoint>&)>& change)
{
    return timeline_ops::updateClip(
        project, clipId,
        [&](Clip& c) {
            LayerLook look = LayerLook::fromJson(c.look);
            for (MaskRef& m : look.masks)
                if (m.uid == uid)
                    change(m.points);
            c.look = look.toJson();
        },
        text, mergeKey);
}

// Canvas position -> local coordinates of a mask (false if not invertible).
bool toMask(const Clip& c, const LayerSpace& space, const QString& uid, Flicks t, QPointF canvas, QPointF& out)
{
    bool ok = false;
    const QTransform inv = (maskTransform(c, uid, t) * space.world).inverted(&ok);
    out = inv.map(canvas);
    return ok;
}

} // namespace

bool dragHandle(Project& project, const LayerSpace& space, const QString& clipId, Flicks t, int id,
                QPointF canvasPos, bool alt, const QString& mergeKey)
{
    const Clip* c = project.timeline()->findClip(clipId);
    if (!c)
        return false;
    if (id >= kMaskBase) {
        const LayerLook look = LayerLook::fromJson(c->look);
        const int m = (id - kMaskBase) / 1000, rest = (id - kMaskBase) % 1000, i = rest / 3, part = rest % 3;
        if (m >= look.masks.size() || i >= look.masks[m].points.size())
            return false;
        const QString uid = look.masks[m].uid;
        QPointF q;
        if (!toMask(*c, space, uid, t, canvasPos, q))
            return false;
        return editMaskPoints(project, clipId, uid, QStringLiteral("Edit Mask Path"), mergeKey,
                              [&](QVector<MaskPoint>& pts) {
                                  MaskPoint& p = pts[i];
                                  if (part == 0 && !alt) {
                                      p.p = q;
                                  } else if (part == 0) { // Alt: pull smooth handles out of a corner
                                      p.out = q - p.p;
                                      p.in = -p.out;
                                  } else {
                                      QPointF& h = part == 1 ? p.in : p.out;
                                      h = q - p.p;
                                      if (!alt) // smooth point: the other handle mirrors
                                          (part == 1 ? p.out : p.in) = -h;
                                  }
                              });
    }
    bool ok = false;
    const QPointF pos = space.parent.inverted(&ok).map(canvasPos);
    if (!ok)
        return false;
    const QVector<PathKey> keys = motionPathKeys(*c);
    int index = -1, kind = -1;
    if (id >= kInBase && id < kInBase + 1000) {
        index = id - kInBase;
        kind = 2;
    } else if (id >= kOutBase && id < kOutBase + 1000) {
        index = id - kOutBase;
        kind = 1;
    } else if (id >= kKeyBase && id < kKeyBase + 1000) {
        index = id - kKeyBase;
        kind = 0;
    }
    if (index < 0 || index >= keys.size())
        return false;
    return timeline_ops::updateClip(
        project, clipId,
        [&](Clip& cl) {
            const QPointF rel = pos - keys[index].pos;
            if (kind == 0 && !alt)
                movePathKey(cl, index, QPointF(std::round(pos.x()), std::round(pos.y())));
            else if (kind == 0) // Alt-drag a key: pull curve handles out of it
                setPathHandle(cl, index, index + 1 < keys.size(), rel, true);
            else
                setPathHandle(cl, index, kind == 1, rel, !alt);
        },
        QStringLiteral("Edit Motion Path"), mergeKey);
}

bool penInput(Project& project, const LayerSpace& space, PenState& pen, Flicks t, QPointF canvasPos, int phase,
              double closeDistance)
{
    const Clip* c = project.timeline()->findClip(pen.clipId);
    if (!c || pen.closed)
        return pen.closed;
    if (phase == 0) {
        if (!pen.maskUid.isEmpty()) {
            const LayerLook look = LayerLook::fromJson(c->look);
            for (const MaskRef& m : look.masks)
                if (m.uid == pen.maskUid && m.points.size() >= 3) {
                    const QPointF first = (maskTransform(*c, m.uid, t) * space.world).map(m.points.first().p);
                    if (QLineF(first, canvasPos).length() <= closeDistance) {
                        pen.closed = true;
                        return true;
                    }
                }
        } else {
            pen.maskUid = layer_ops::addMask(project, pen.clipId, MaskRef::Shape::Path, QSizeF());
            if (pen.maskUid.isEmpty())
                return false;
            c = project.timeline()->findClip(pen.clipId);
        }
        QPointF q;
        if (!toMask(*c, space, pen.maskUid, t, canvasPos, q))
            return false;
        int added = -1;
        editMaskPoints(project, pen.clipId, pen.maskUid, QStringLiteral("Add Mask Point"), {},
                       [&](QVector<MaskPoint>& pts) {
                           pts.push_back({q, {}, {}});
                           added = int(pts.size()) - 1;
                       });
        pen.point = added;
        return false;
    }
    // Dragging after the click: pull out smooth handles for the new point.
    if (pen.point < 0 || pen.maskUid.isEmpty())
        return false;
    QPointF q;
    if (!toMask(*c, space, pen.maskUid, t, canvasPos, q))
        return false;
    const int idx = pen.point;
    editMaskPoints(project, pen.clipId, pen.maskUid, QStringLiteral("Add Mask Point"),
                   QStringLiteral("pen-%1-%2").arg(pen.maskUid).arg(idx), [&](QVector<MaskPoint>& pts) {
                       if (idx >= pts.size())
                           return;
                       MaskPoint& p = pts[idx];
                       const QPointF v = q - p.p;
                       const bool curve = QLineF(QPointF(), v).length() > 2.0;
                       p.out = curve ? v : QPointF();
                       p.in = curve ? -v : QPointF();
                   });
    if (phase == 2)
        pen.point = -1;
    return false;
}

bool penFinish(Project& project, PenState& pen)
{
    bool kept = false;
    if (!pen.maskUid.isEmpty())
        if (const Clip* c = project.timeline()->findClip(pen.clipId)) {
            const LayerLook look = LayerLook::fromJson(c->look);
            for (const MaskRef& m : look.masks)
                if (m.uid == pen.maskUid)
                    kept = m.points.size() >= 3;
            if (!kept)
                layer_ops::removeMask(project, pen.clipId, pen.maskUid);
        }
    pen = {};
    return kept;
}

} // namespace mf::path_edit
