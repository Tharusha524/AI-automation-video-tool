// Motion paths (curved movement between position keys) and bezier path
// masks drawn with the pen tool.
#include "ClipInspector.h"
#include "Compositor.h"
#include "Layers.h"
#include "MainWindow.h"
#include "MonitorPanel.h"
#include "MotionPath.h"
#include "PathEditing.h"
#include "PlaybackEngine.h"
#include "Project.h"
#include "TimelineCommands.h"
#include "TimelinePanel.h"
#include "TimelineWidget.h"
#include "AppSettings.h"

#include <QDir>
#include <QJsonDocument>
#include <QLineF>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <cmath>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

Clip mover(QPointF a, QPointF b, Flicks t0 = 0, Flicks t1 = 2 * S)
{
    Clip c;
    c.id = Timeline::newId();
    c.kind = ClipKind::Solid;
    c.duration = 10 * S;
    Property x, y;
    x.setKey(t0, a.x());
    x.setKey(t1, b.x());
    y.setKey(t0, a.y());
    y.setKey(t1, b.y());
    for (Property* p : {&x, &y})
        for (Keyframe& k : p->keys)
            k.out = Easing::linear();
    c.props[prop::PosX] = x;
    c.props[prop::PosY] = y;
    return c;
}

double dist(QPointF a, QPointF b) { return QLineF(a, b).length(); }
} // namespace

TEST(MotionPath, StraightKeysBehaveAsBefore)
{
    Clip c = mover({0, 0}, {200, 100});
    EXPECT_FALSE(hasMotionPath(c));
    for (double s : {0.0, 0.5, 1.0, 1.7, 3.0}) {
        const Flicks t = time::fromSeconds(s);
        const QPointF p = layerPosition(c, t);
        EXPECT_DOUBLE_EQ(p.x(), c.value(prop::PosX, t));
        EXPECT_DOUBLE_EQ(p.y(), c.value(prop::PosY, t));
    }
    // No handles: nothing extra in the saved file.
    const QByteArray json = QJsonDocument(propertiesToJson(c.props)).toJson(QJsonDocument::Compact);
    EXPECT_FALSE(json.contains("\"si\"")) << json.constData();
    EXPECT_FALSE(json.contains("\"so\""));
}

TEST(MotionPath, CurveWithEvenSpeed)
{
    Clip c = mover({0, 0}, {200, 0});
    ASSERT_TRUE(setPathHandle(c, 0, true, {0, -100}, true));
    ASSERT_TRUE(setPathHandle(c, 1, false, {0, -100}, true));
    EXPECT_TRUE(hasMotionPath(c));
    // Ends on the keys, arc through y = -75 in the middle (symmetrical curve).
    EXPECT_NEAR(dist(layerPosition(c, 0), {0, 0}), 0, 1e-6);
    EXPECT_NEAR(dist(layerPosition(c, 2 * S), {200, 0}), 0, 1e-6);
    const QPointF mid = layerPosition(c, S);
    EXPECT_NEAR(mid.x(), 100, 0.5);
    EXPECT_NEAR(mid.y(), -75, 0.5);
    // Linear easing = the same distance every step (arc length, not curve parameter).
    double mn = 1e9, mx = 0;
    QPointF prev = layerPosition(c, 0);
    for (int i = 1; i <= 20; ++i) {
        const QPointF p = layerPosition(c, Flicks(2 * S * i / 20));
        mn = std::min(mn, dist(p, prev));
        mx = std::max(mx, dist(p, prev));
        prev = p;
    }
    EXPECT_LT(mx / mn, 1.03) << "steps " << mn << " .. " << mx;
    // Handles survive save / load.
    const PropertyMap back = propertiesFromJson(propertiesToJson(c.props));
    EXPECT_EQ(back.value(prop::PosX).keys[0].spatialOut, QPointF(0, -100));
    EXPECT_EQ(back.value(prop::PosX).keys[1].spatialIn, QPointF(0, -100));
    EXPECT_EQ(back, c.props);
    // Straight again.
    ASSERT_TRUE(straightMotionPath(c));
    EXPECT_FALSE(hasMotionPath(c));
    EXPECT_NEAR(layerPosition(c, S).y(), 0, 1e-9);
}

TEST(MotionPath, SmoothPathThroughAllKeys)
{
    Clip c = mover({0, 0}, {200, 0}, 0, 2 * S);
    c.props[prop::PosX].setKey(4 * S, 200);
    c.props[prop::PosY].setKey(4 * S, 200);
    // X and Y keys at different times are merged first.
    c.props[prop::PosY].setKey(3 * S, 150);
    ASSERT_TRUE(smoothMotionPath(c));
    EXPECT_EQ(c.props[prop::PosX].keys.size(), 4);
    EXPECT_EQ(c.props[prop::PosY].keys.size(), 4);
    EXPECT_TRUE(hasMotionPath(c));
    for (const PathKey& k : motionPathKeys(c))
        EXPECT_NEAR(dist(layerPositionAtSource(c, k.time), k.pos), 0, 1e-6);
    // The corner at (200,0) is rounded: just before it the layer is already turning.
    const QPointF before = layerPosition(c, Flicks(1.9 * S));
    EXPECT_GT(before.y(), -50);
    EXPECT_NE(before.y(), 0.0) << "the curve leaves the straight line";
}

TEST(MotionPath, OrientAlongPath)
{
    Clip c = mover({0, 0}, {100, 100});
    c.props[prop::AutoOrient].value = 1;
    EXPECT_NEAR(pathAngle(c, S), 45, 1e-6);
    QTransform m = localTransform(c, S);
    // The layer's +x axis points along the movement (down-right).
    const QPointF axis = m.map(QPointF(1, 0)) - m.map(QPointF(0, 0));
    EXPECT_NEAR(std::atan2(axis.y(), axis.x()) * 180 / 3.14159265358979, 45, 1e-6);
    // After the last key it keeps facing the last direction instead of snapping to 0.
    EXPECT_NEAR(pathAngle(c, 5 * S), 45, 1e-6);
    // Upward curve: starts heading up.
    Clip arc = mover({0, 0}, {200, 0});
    setPathHandle(arc, 0, true, {0, -100}, true);
    EXPECT_NEAR(pathAngle(arc, 0), -90, 1e-6);
}

TEST(PathMask, RendersBezierShapeAndSaves)
{
    Clip red;
    red.id = Timeline::newId();
    red.kind = ClipKind::Solid;
    red.duration = 10 * S;
    SolidStyle st;
    st.color = 0xFFFF0000;
    red.content = st.toJson();
    LayerLook look;
    MaskRef m;
    m.uid = "p";
    m.shape = MaskRef::Shape::Path;
    // Triangle in content coordinates (canvas 200x100, centre 0,0).
    m.points = {{{-60, -40}, {}, {}}, {{60, -40}, {}, {}}, {{0, 40}, {}, {}}};
    look.masks = {m};
    red.look = look.toJson();
    red.props[maskPropertyName("p", "opacity")].value = 100;

    auto ctx = std::make_shared<RenderContext>();
    ctx->canvas = QSize(200, 100);
    ctx->fps = {25, 1};
    Track tr;
    tr.id = "v0";
    tr.type = TrackType::Video;
    tr.clips = {red};
    ctx->timeline.tracks = {tr};
    ctx->timeline.duration = 10 * S;
    Compositor comp;
    QImage img = comp.render(*ctx, S, QSize(200, 100));
    EXPECT_EQ(img.pixelColor(100, 30).red(), 255) << "inside the triangle";
    EXPECT_EQ(img.pixelColor(100, 95).red(), 0) << "below the tip";
    EXPECT_EQ(img.pixelColor(50, 80).red(), 0) << "outside the slanted edge";

    // Curved bottom edge: an out handle bulges the edge between point 1 and 2.
    look.masks[0].points[1].out = {40, 60};
    red.look = look.toJson();
    ctx->timeline.tracks[0].clips = {red};
    img = comp.render(*ctx, S, QSize(200, 100));
    EXPECT_EQ(img.pixelColor(150, 30).red(), 255) << "the bulge covers more on the right";

    // JSON round trip keeps the points.
    const LayerLook back = LayerLook::fromJson(red.look);
    ASSERT_EQ(back.masks.size(), 1);
    EXPECT_EQ(back.masks[0].shape, MaskRef::Shape::Path);
    EXPECT_EQ(back.masks[0].points, look.masks[0].points);
}

TEST(PathEditing, PenMaskAndMotionPathOnTheMonitor)
{
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ProjectSettings ps;
    ps.name = QStringLiteral("Paths");
    ASSERT_TRUE(w.newProject(ps, QDir(dir.path()).filePath(QStringLiteral("Paths.mfproj"))));
    SolidStyle st;
    st.color = 0xFF00C000;
    w.addLayer(ClipKind::Solid, st.toJson());
    const QString id = w.timelinePanel()->timeline()->selectedClips().value(0);
    ASSERT_FALSE(id.isEmpty());
    w.engine()->seek(S);
    w.rebuildRenderContext();
    const QSize canvas(w.project()->settings().width, w.project()->settings().height);
    const QPointF centre(canvas.width() / 2.0, canvas.height() / 2.0);
    FrameView* view = w.monitor()->view();

    // --- Pen: three points (the second one dragged into a curve), then close.
    emit w.clipInspector()->penMaskRequested(id);
    ASSERT_TRUE(view->penMode());
    auto click = [&](QPointF p, QPointF dragTo = {}) {
        emit view->penInput(p, 0);
        if (!dragTo.isNull())
            emit view->penInput(dragTo, 1);
        emit view->penInput(dragTo.isNull() ? p : dragTo, 2);
    };
    click(centre + QPointF(-200, -200));
    click(centre + QPointF(200, -200), centre + QPointF(300, -200));
    click(centre + QPointF(0, 200));
    click(centre + QPointF(-198, -199)); // the first point: closes the shape
    EXPECT_FALSE(view->penMode());
    const auto masks = [&] { return LayerLook::fromJson(w.project()->timeline()->findClip(id)->look).masks; };
    ASSERT_EQ(masks().size(), 1);
    ASSERT_EQ(masks()[0].points.size(), 3);
    EXPECT_EQ(masks()[0].points[0].p, QPointF(-200, -200));
    EXPECT_EQ(masks()[0].points[1].out, QPointF(100, 0));
    EXPECT_EQ(masks()[0].points[1].in, QPointF(-100, 0));
    EXPECT_TRUE(masks()[0].points[2].out.isNull());

    w.rebuildRenderContext();
    Compositor comp;
    QImage img = comp.render(*w.engine()->context(), S, canvas);
    EXPECT_EQ(img.pixelColor(int(centre.x()), int(centre.y() - 100)).green(), 0xC0) << "inside the drawn shape";
    EXPECT_EQ(img.pixelColor(50, 50).green(), 0) << "outside";
    // Handles on the monitor: 3 points + the 2 curve handles.
    EXPECT_EQ(view->editOverlay().handles.size(), 5);

    // Drag the first point; one undo step puts it back.
    const int undoBefore = w.project()->undoStack()->count();
    emit view->handleDragged(path_edit::kMaskBase, centre + QPointF(-230, -220), false, false);
    emit view->handleDragged(path_edit::kMaskBase, centre + QPointF(-260, -240), true, false);
    EXPECT_EQ(masks()[0].points[0].p, QPointF(-260, -240));
    EXPECT_EQ(w.project()->undoStack()->count(), undoBefore + 1) << "a drag is one undo step";
    w.project()->undoStack()->undo();
    EXPECT_EQ(masks()[0].points[0].p, QPointF(-200, -200));

    // A pen with fewer than 3 points leaves nothing behind.
    emit w.clipInspector()->penMaskRequested(id);
    click(centre);
    emit view->penFinished();
    EXPECT_EQ(masks().size(), 1);

    // --- Motion path: two position keys, then Alt-drag a key to curve the path.
    timeline_ops::updateClip(*w.project(), id, [](Clip& c) {
        Property x, y;
        x.setKey(c.sourceIn, -300);
        x.setKey(c.sourceIn + 2 * S, 300);
        y.setKey(c.sourceIn, 0);
        y.setKey(c.sourceIn + 2 * S, 0);
        c.props[prop::PosX] = x;
        c.props[prop::PosY] = y;
    }, QStringLiteral("keys"));
    w.rebuildRenderContext();
    bool sawKeys = false;
    for (const FrameView::EditHandle& h : view->editOverlay().handles)
        sawKeys = sawKeys || h.id == path_edit::kKeyBase + 1;
    EXPECT_TRUE(sawKeys) << "position keys are shown on the monitor";
    emit view->handleDragged(path_edit::kKeyBase, centre + QPointF(-300, -200), true, true);
    const Clip* c = w.project()->timeline()->findClip(id);
    ASSERT_TRUE(hasMotionPath(*c));
    EXPECT_EQ(c->props.value(prop::PosX).keys[0].spatialOut, QPointF(0, -200));
    EXPECT_LT(layerPosition(*c, c->start + S).y(), -50) << "the layer now moves along an upward curve";
    // Dragging the new handle (no Alt) mirrors nothing on the first key, reshapes the curve.
    emit view->handleDragged(path_edit::kOutBase, centre + QPointF(-300, 200), true, false);
    c = w.project()->timeline()->findClip(id);
    EXPECT_GT(layerPosition(*c, c->start + S).y(), 50);
    ASSERT_TRUE(w.saveProject());
}
