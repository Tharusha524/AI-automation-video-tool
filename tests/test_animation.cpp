#include "Animation.h"
#include "Compositor.h"
#include "Layers.h"
#include "Project.h"
#include "ProjectStore.h"
#include "TestMedia.h"
#include "TimelineCommands.h"

#include <QDir>
#include <QElapsedTimer>
#include <QPainter>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

Property keyed(std::initializer_list<std::pair<double, double>> secValue, Easing e = Easing::linear())
{
    Property p;
    for (auto [sec, v] : secValue) {
        Keyframe k;
        k.time = time::fromSeconds(sec);
        k.value = v;
        k.out = e;
        p.keys.push_back(k);
    }
    return p;
}

Clip solid(quint32 colour, Flicks start = 0, Flicks dur = 10 * S)
{
    Clip c;
    c.id = Timeline::newId();
    c.kind = ClipKind::Solid;
    SolidStyle s;
    s.color = colour;
    c.content = s.toJson();
    c.start = start;
    c.duration = dur;
    return c;
}

Clip shape(double w, double h, quint32 colour)
{
    Clip c;
    c.id = Timeline::newId();
    c.kind = ClipKind::Shape;
    ShapeStyle s;
    s.width = w;
    s.height = h;
    s.fill = colour;
    c.content = s.toJson();
    c.duration = 10 * S;
    return c;
}

std::shared_ptr<RenderContext> canvasCtx(QSize canvas, QVector<Clip> layersBottomToTop)
{
    auto ctx = std::make_shared<RenderContext>();
    ctx->canvas = canvas;
    ctx->fps = {25, 1};
    for (int i = 0; i < layersBottomToTop.size(); ++i) {
        Track t;
        t.id = QStringLiteral("v%1").arg(i);
        t.type = TrackType::Video;
        t.clips = {layersBottomToTop[i]};
        ctx->timeline.tracks.push_back(t);
    }
    ctx->timeline.duration = 10 * S;
    return ctx;
}

QColor px(const QImage& img, int x, int y) { return img.pixelColor(x, y); }

struct Fixture {
    Project p;
    QString v1;
    Fixture() { v1 = p.timeline()->trackIds(TrackType::Video)[0]; }
};
} // namespace

// ================================================================= easing
TEST(Easing, PresetsAndCssReference)
{
    for (const Easing& e : {Easing::linear(), Easing::easeIn(), Easing::easeOut(), Easing::easeInOut(), Easing::backOut()}) {
        EXPECT_NEAR(e.apply(0.0), 0.0, 1e-6) << e.name().toStdString();
        EXPECT_NEAR(e.apply(1.0), 1.0, 1e-6) << e.name().toStdString();
    }
    EXPECT_NEAR(Easing::easeInOut().apply(0.5), 0.5, 1e-4);
    EXPECT_LT(Easing::easeIn().apply(0.25), 0.25);
    EXPECT_GT(Easing::easeOut().apply(0.25), 0.25);
    // CSS "ease" = cubic-bezier(0.25, 0.1, 0.25, 1) at t = 0.5 is 0.8024 (browser reference value).
    EXPECT_NEAR(Easing::bezier(0.25, 0.1, 0.25, 1.0).apply(0.5), 0.8024, 1e-3);
    // Back-out overshoots past 1 before settling.
    double peak = 0;
    for (int i = 0; i <= 100; ++i)
        peak = std::max(peak, Easing::backOut().apply(i / 100.0));
    EXPECT_GT(peak, 1.05);
    EXPECT_EQ(Easing::hold().apply(0.99), 0.0);
}

TEST(Property, InterpolatesHoldsAndClamps)
{
    Property p = keyed({{1.0, 10.0}, {3.0, 30.0}});
    EXPECT_EQ(p.valueAt(0), 10.0) << "before the first key";
    EXPECT_EQ(p.valueAt(10 * S), 30.0) << "after the last key";
    EXPECT_NEAR(p.valueAt(2 * S), 20.0, 1e-9);
    p.keys[0].out = Easing::hold();
    EXPECT_EQ(p.valueAt(2 * S), 10.0);
    EXPECT_EQ(p.valueAt(3 * S), 30.0);

    p.setKey(2 * S, 99.0); // inserted key inherits the segment's easing
    ASSERT_EQ(p.keys.size(), 3);
    EXPECT_EQ(p.keys[1].out.type, Easing::Type::Hold);
    p.setKey(2 * S, 50.0); // replace
    EXPECT_EQ(p.keys.size(), 3);
    EXPECT_EQ(p.valueAt(2 * S), 50.0);

    Property single = keyed({{1.0, 7.0}});
    EXPECT_TRUE(single.removeKeyAt(1 * S));
    EXPECT_FALSE(single.animated());
    EXPECT_EQ(single.value, 7.0) << "last key's value becomes the static value";
}

TEST(Property, JsonRoundTrip)
{
    PropertyMap m;
    m[prop::PosX] = keyed({{0.0, -100.0}, {1.5, 250.5}}, Easing::backOut());
    m[prop::Opacity].value = 42.0;
    const PropertyMap back = propertiesFromJson(propertiesToJson(m));
    EXPECT_EQ(back, m);
}

// ============================================================ operations
TEST(LayerOps, StaticVsAnimatedEditsAndMergedUndo)
{
    Fixture f;
    const QString id = timeline_ops::addGenerated(f.p, ClipKind::Solid, SolidStyle().toJson(), 0, 4 * S, f.v1);
    ASSERT_FALSE(id.isEmpty());
    const auto clip = [&] { return *f.p.timeline()->findClip(id); };
    EXPECT_EQ(clip().value(prop::ScaleX, 0), 100.0) << "default scale";

    // Dragging a value: 10 edits become ONE undo step.
    const int before = f.p.undoStack()->count();
    for (int i = 1; i <= 10; ++i)
        timeline_ops::setProperty(f.p, id, prop::PosX, 0, i * 10.0);
    EXPECT_EQ(f.p.undoStack()->count(), before + 1);
    EXPECT_EQ(clip().value(prop::PosX, 2 * S), 100.0);
    f.p.undoStack()->undo();
    EXPECT_EQ(clip().value(prop::PosX, 0), 0.0);

    // Touching a never-set property keeps its default (regression: scale 0).
    timeline_ops::setKeyEasing(f.p, id, prop::ScaleY, 0, Easing::easeIn());
    EXPECT_EQ(clip().value(prop::ScaleY, 0), 100.0);

    // Animate: key at 0 s, then a new value at 2 s makes a second key.
    ASSERT_TRUE(timeline_ops::setAnimated(f.p, id, prop::Opacity, 0, true));
    f.p.undoStack()->breakMerge();
    timeline_ops::setProperty(f.p, id, prop::Opacity, 2 * S, 0.0);
    EXPECT_EQ(clip().props[prop::Opacity].keys.size(), 2);
    EXPECT_NEAR(clip().value(prop::Opacity, 1 * S), 50.0, 1e-9);

    // Stop animating keeps the value at the playhead.
    ASSERT_TRUE(timeline_ops::setAnimated(f.p, id, prop::Opacity, 1 * S, false));
    EXPECT_FALSE(clip().props[prop::Opacity].animated());
    EXPECT_NEAR(clip().value(prop::Opacity, 3 * S), 50.0, 1e-9);
}

TEST(LayerOps, KeyframesStayWithContentWhenMovedOrTrimmed)
{
    Fixture f;
    const QString id = timeline_ops::addGenerated(f.p, ClipKind::Solid, SolidStyle().toJson(), 2 * S, 6 * S, f.v1);
    timeline_ops::setAnimated(f.p, id, prop::Rotation, 2 * S, true); // key at clip start (rot 0)
    f.p.undoStack()->breakMerge();
    timeline_ops::setProperty(f.p, id, prop::Rotation, 6 * S, 90.0); // 4 s into the clip
    const auto clip = [&] { return *f.p.timeline()->findClip(id); };
    EXPECT_NEAR(clip().value(prop::Rotation, 4 * S), 45.0, 1e-9);

    timeline_ops::moveClips(f.p, {id}, 3 * S, {});
    EXPECT_NEAR(clip().value(prop::Rotation, 7 * S), 45.0, 1e-9) << "animation moved with the clip";

    timeline_ops::trimClip(f.p, id, edit::Edge::Start, 6 * S, false); // cut the first second
    EXPECT_NEAR(clip().value(prop::Rotation, 7 * S), 45.0, 1e-9) << "trimming doesn't shift the animation";
}

TEST(LayerOps, ParentingRefusesCycles)
{
    Fixture f;
    const QString a = timeline_ops::addGenerated(f.p, ClipKind::Shape, ShapeStyle().toJson(), 0, 5 * S);
    const QString b = timeline_ops::addGenerated(f.p, ClipKind::Shape, ShapeStyle().toJson(), 0, 5 * S);
    const QString c = timeline_ops::addGenerated(f.p, ClipKind::Shape, ShapeStyle().toJson(), 0, 5 * S);
    EXPECT_TRUE(timeline_ops::setParent(f.p, b, a));
    EXPECT_TRUE(timeline_ops::setParent(f.p, c, b));
    EXPECT_FALSE(timeline_ops::setParent(f.p, a, c)) << "a -> c -> b -> a would be a cycle";
    EXPECT_FALSE(timeline_ops::setParent(f.p, a, a));
    EXPECT_TRUE(timeline_ops::setParent(f.p, c, {}));
}

TEST(LayerOps, AddGeneratedFindsOrCreatesTrack)
{
    Fixture f;
    const int tracks = int(f.p.timeline()->tracks().size());
    const QString a = timeline_ops::addGenerated(f.p, ClipKind::Text, TextStyle().toJson(), 0, 3 * S);
    const QString b = timeline_ops::addGenerated(f.p, ClipKind::Text, TextStyle().toJson(), 0, 3 * S);
    const QString c = timeline_ops::addGenerated(f.p, ClipKind::Text, TextStyle().toJson(), 0, 3 * S);
    QString ta, tb, tc;
    f.p.timeline()->findClip(a, &ta);
    f.p.timeline()->findClip(b, &tb);
    f.p.timeline()->findClip(c, &tc);
    EXPECT_NE(ta, tb);
    EXPECT_EQ(int(f.p.timeline()->tracks().size()), tracks + 1) << "two video tracks used, then a new one";
    f.p.undoStack()->undo();
    EXPECT_EQ(int(f.p.timeline()->tracks().size()), tracks) << "undo removes the added track";
    EXPECT_EQ(f.p.timeline()->findClip(c), nullptr);
}

TEST(LayerStore, RoundTripFormat3)
{
    QTemporaryDir dir;
    Fixture f;
    TextStyle ts;
    ts.text = QStringLiteral("Hello සිංහල");
    ts.in.type = TextAnimation::Type::SlideUp;
    ts.in.unit = TextAnimation::Unit::Word;
    const QString t = timeline_ops::addGenerated(f.p, ClipKind::Text, ts.toJson(), 0, 3 * S);
    const QString s = timeline_ops::addGenerated(f.p, ClipKind::Shape, ShapeStyle().toJson(), 0, 3 * S);
    timeline_ops::setAnimated(f.p, t, prop::PosY, 0, true);
    timeline_ops::setParent(f.p, t, s);
    const QString file = QDir(dir.path()).filePath("layers.mfproj");
    QString err;
    ASSERT_TRUE(ProjectStore::save(f.p, file, {}, &err)) << err.toStdString();
    Project q;
    const LoadResult r = ProjectStore::load(q, file);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(q.timeline()->tracks(), f.p.timeline()->tracks());
    const Clip* tc = q.timeline()->findClip(t);
    ASSERT_TRUE(tc);
    EXPECT_EQ(TextStyle::fromJson(tc->content), ts);
    EXPECT_EQ(tc->parentId, s);
}

// =============================================================== render
TEST(LayerRender, TransformOpacityCropAndParenting)
{
    const QSize canvas(200, 100);
    Clip red = solid(0xFFFF0000);
    Compositor comp;

    // Plain solid fills the canvas.
    auto ctx = canvasCtx(canvas, {red});
    QImage img = comp.render(*ctx, S, canvas);
    EXPECT_EQ(px(img, 5, 5), QColor(255, 0, 0));

    // 50 % scale, moved right by 50 px: left edge black, (150,50) red.
    red.props[prop::ScaleX].value = 50;
    red.props[prop::ScaleY].value = 50;
    red.props[prop::PosX].value = 50;
    ctx = canvasCtx(canvas, {red});
    img = comp.render(*ctx, S, canvas);
    EXPECT_EQ(px(img, 20, 50), QColor(0, 0, 0));
    EXPECT_EQ(px(img, 150, 50), QColor(255, 0, 0));
    EXPECT_EQ(px(img, 150, 10), QColor(0, 0, 0)) << "height is halved";

    // 50 % opacity over black -> half red.
    Clip half = solid(0xFFFF0000);
    half.props[prop::Opacity].value = 50;
    img = comp.render(*canvasCtx(canvas, {half}), S, canvas);
    EXPECT_NEAR(px(img, 100, 50).red(), 128, 3);

    // Rotation 90 degrees: a 160x20 bar becomes vertical.
    Clip bar = shape(160, 20, 0xFF00FF00);
    bar.props[prop::Rotation].value = 90;
    img = comp.render(*canvasCtx(canvas, {bar}), S, canvas);
    EXPECT_EQ(px(img, 100, 15).green(), 255) << "above centre is now covered";
    EXPECT_EQ(px(img, 160, 50).green(), 0) << "right of centre is now empty";

    // Crop the right half of a solid.
    Clip cropped = solid(0xFF0000FF);
    cropped.props[prop::CropR].value = 50;
    img = comp.render(*canvasCtx(canvas, {cropped}), S, canvas);
    EXPECT_EQ(px(img, 50, 50).blue(), 255);
    EXPECT_EQ(px(img, 150, 50).blue(), 0);

    // Parenting: moving the parent moves the child.
    Clip parent = shape(10, 10, 0x00000000); // invisible null-like parent
    parent.props[prop::PosX].value = -60;
    Clip child = shape(20, 20, 0xFFFFFFFF);
    child.parentId = parent.id;
    img = comp.render(*canvasCtx(canvas, {parent, child}), S, canvas);
    EXPECT_EQ(px(img, 40, 50), QColor(255, 255, 255)) << "child follows parent to x=40";
    EXPECT_EQ(px(img, 100, 50), QColor(0, 0, 0));
}

TEST(LayerRender, KeyframedPositionMovesOverTime)
{
    const QSize canvas(200, 100);
    Clip box = shape(20, 20, 0xFFFFFFFF);
    box.props[prop::PosX] = keyed({{0.0, -80.0}, {2.0, 80.0}}, Easing::easeInOut());
    Compositor comp;
    auto ctx = canvasCtx(canvas, {box});
    EXPECT_EQ(px(comp.render(*ctx, 0, canvas), 20, 50).red(), 255);
    EXPECT_EQ(px(comp.render(*ctx, 1 * S, canvas), 100, 50).red(), 255) << "midway (ease in-out is symmetric)";
    EXPECT_EQ(px(comp.render(*ctx, 2 * S, canvas), 180, 50).red(), 255);
}

TEST(TextLayout, UnitsAndGraphemes)
{
    TextStyle s;
    s.text = QStringLiteral("Hi there\nSecond");
    auto l = layoutText(s, 0);
    EXPECT_EQ(l->charCount, 13);
    EXPECT_EQ(l->wordCount, 3);
    EXPECT_EQ(l->lineCount, 2);
    EXPECT_NEAR(l->bounds.center().x(), 0.0, 1e-6);
    // Sinhala: combining signs stay with their base letter (fewer graphemes than code units).
    s.text = QStringLiteral("ශ්‍රී ලංකා");
    l = layoutText(s, 0);
    EXPECT_GT(l->charCount, 0);
    EXPECT_LT(l->charCount, int(s.text.size()) - 1);
    EXPECT_EQ(l->wordCount, 2);
    // Tracking widens the block.
    s.text = QStringLiteral("ABCDE");
    EXPECT_GT(layoutText(s, 40)->bounds.width(), layoutText(s, 0)->bounds.width() + 150);
}

TEST(TextAnimation, StaggeredInAndOut)
{
    TextAnimation in;
    in.type = TextAnimation::Type::Fade;
    in.duration = 1.0;
    in.stagger = 0.5;
    in.easing = Easing::linear();
    // Unit 0 is half visible at 0.5 s; unit 1 starts at 0.5 s.
    EXPECT_NEAR(evaluateTextAnimation(in, true, 0, 3, 0.5, 10, 100).opacity, 0.5, 1e-9);
    EXPECT_NEAR(evaluateTextAnimation(in, true, 1, 3, 0.5, 10, 100).opacity, 0.0, 1e-9);
    EXPECT_NEAR(evaluateTextAnimation(in, true, 2, 3, 2.0, 10, 100).opacity, 1.0, 1e-9);
    in.order = TextAnimation::Order::Backward;
    EXPECT_NEAR(evaluateTextAnimation(in, true, 2, 3, 0.5, 10, 100).opacity, 0.5, 1e-9) << "last unit goes first";

    TextAnimation out = in;
    out.order = TextAnimation::Order::Forward;
    // Out total = 1 + 2*0.5 = 2 s, so it starts at 8 s in a 10 s clip.
    EXPECT_NEAR(evaluateTextAnimation(out, false, 0, 3, 7.9, 10, 100).opacity, 1.0, 1e-9);
    EXPECT_NEAR(evaluateTextAnimation(out, false, 0, 3, 9.0, 10, 100).opacity, 0.0, 1e-9);

    TextAnimation slide;
    slide.type = TextAnimation::Type::SlideUp;
    slide.easing = Easing::linear();
    slide.duration = 1.0;
    EXPECT_NEAR(evaluateTextAnimation(slide, true, 0, 1, 0.0, 10, 100).dy, 50.0, 1e-9);
}

TEST(TextRender, DrawsInsideItsBoundsAndAnimates)
{
    const QSize canvas(400, 200);
    Clip text;
    text.id = "t";
    text.kind = ClipKind::Text;
    TextStyle s;
    s.text = QStringLiteral("MOTION");
    s.size = 60;
    s.in.type = TextAnimation::Type::Fade;
    s.in.unit = TextAnimation::Unit::Character;
    s.in.duration = 0.5;
    s.in.stagger = 0.1;
    text.content = s.toJson();
    text.duration = 4 * S;
    auto ctx = canvasCtx(canvas, {text});
    Compositor comp;
    auto litPixels = [](const QImage& img) {
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                n += qGray(img.pixel(x, y)) > 128;
        return n;
    };
    const int atStart = litPixels(comp.render(*ctx, 0, canvas));
    const int midway = litPixels(comp.render(*ctx, time::fromSeconds(0.45), canvas));
    const QImage done = comp.render(*ctx, 2 * S, canvas);
    const int full = litPixels(done);
    EXPECT_EQ(atStart, 0) << "fade-in starts invisible";
    EXPECT_GT(midway, 0);
    EXPECT_LT(midway, full);
    EXPECT_GT(full, 1500);
    // Nothing outside the layout bounds.
    const QRectF b = layoutText(s, 0)->bounds.translated(200, 100).adjusted(-2, -2, 2, 2);
    for (int y = 0; y < done.height(); y += 3)
        for (int x = 0; x < done.width(); x += 3)
            if (!b.contains(x, y))
                ASSERT_LT(qGray(done.pixel(x, y)), 40) << x << "," << y;
}

TEST(Shapes, TrimPathLengthAndStar)
{
    ShapeStyle s;
    s.width = 100;
    s.height = 100;
    const QPainterPath half = trimPath(shapePath(s), 0, 50);
    double len = 0;
    for (const QPolygonF& poly : half.toSubpathPolygons())
        for (int i = 1; i < poly.size(); ++i)
            len += QLineF(poly[i - 1], poly[i]).length();
    EXPECT_NEAR(len, 200.0, 1.0);
    EXPECT_TRUE(trimPath(shapePath(s), 30, 30).isEmpty());
    s.type = ShapeStyle::Type::Star;
    s.points = 5;
    EXPECT_EQ(shapePath(s).toSubpathPolygons().first().size(), 11); // 10 points + closing point
}

TEST(LayerRender, SixLayerCompositionSpeed)
{
    // Video + image + 2 animated texts + 2 shapes at 1/2 preview of 1080p.
    const auto& tm = test::media();
    auto ctx = std::make_shared<RenderContext>();
    ctx->canvas = QSize(1920, 1080);
    ctx->fps = {30, 1};
    MediaRef v;
    v.id = "hd";
    v.path = tm.hd;
    v.type = MediaType::Video;
    v.width = 1920;
    v.height = 1080;
    MediaRef pic;
    pic.id = "pic";
    pic.path = tm.png;
    pic.type = MediaType::Image;
    pic.width = 640;
    pic.height = 360;
    ctx->media.insert("hd", v);
    ctx->media.insert("pic", pic);
    QVector<Clip> layers;
    Clip vc;
    vc.id = "vc";
    vc.mediaId = "hd";
    vc.duration = 4 * S;
    layers << vc;
    Clip pc = vc;
    pc.id = "pc";
    pc.mediaId = "pic";
    pc.props[prop::ScaleX].value = pc.props[prop::ScaleY].value = 40;
    pc.props[prop::Rotation] = keyed({{0, 0}, {4, 360}});
    layers << pc;
    for (int i = 0; i < 2; ++i) {
        Clip t;
        t.id = QStringLiteral("t%1").arg(i);
        t.kind = ClipKind::Text;
        TextStyle ts;
        ts.text = i ? QStringLiteral("Big Summer Sale") : QStringLiteral("Up to 50% off everything");
        ts.in.type = TextAnimation::Type::Pop;
        ts.in.easing = Easing::backOut();
        ts.strokeWidth = 4;
        ts.stroke = 0xFF000000;
        t.content = ts.toJson();
        t.duration = 4 * S;
        t.props[prop::PosY].value = i ? -250 : 250;
        layers << t;
    }
    for (int i = 0; i < 2; ++i) {
        Clip sc = shape(400, 120, 0xCC3D8BFD);
        sc.props[prop::TrimEnd] = keyed({{0, 0}, {2, 100}});
        sc.props[prop::PosX].value = i ? 500 : -500;
        layers << sc;
    }
    ctx = [&] {
        auto c = canvasCtx(QSize(1920, 1080), layers);
        c->media = ctx->media;
        return c;
    }();
    Compositor comp;
    comp.render(*ctx, 0, QSize(960, 540)); // warm up (open decoder, layouts)
    QElapsedTimer timer;
    timer.start();
    const int frames = 60;
    for (int f = 0; f < frames; ++f)
        comp.render(*ctx, time::frameToFlicks(f, {30, 1}), QSize(960, 540));
    const double ms = double(timer.elapsed()) / frames;
    std::cout << "[ perf ] 6-layer motion graphics frame at 960x540: " << ms << " ms\n";
    EXPECT_LT(ms, 33.0) << "must allow 30 fps preview";
}
