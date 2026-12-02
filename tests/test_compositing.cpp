#include "Compositor.h"
#include "Effects.h"
#include "Layers.h"
#include "TestMedia.h"

#include <QElapsedTimer>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;
const QSize kCanvas(200, 100);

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

Clip box(double w, double h, quint32 colour)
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

void setLook(Clip& c, const LayerLook& l) { c.look = l.toJson(); }

EffectRef effect(const QString& type, const QString& uid = QStringLiteral("e1"))
{
    EffectRef e;
    e.uid = uid;
    e.type = type;
    return e;
}

// One clip per track, bottom to top.
std::shared_ptr<RenderContext> ctxOf(QVector<QVector<Clip>> tracks)
{
    auto ctx = std::make_shared<RenderContext>();
    ctx->canvas = kCanvas;
    ctx->fps = {25, 1};
    for (int i = 0; i < tracks.size(); ++i) {
        Track t;
        t.id = QStringLiteral("v%1").arg(i);
        t.type = TrackType::Video;
        t.clips = tracks[i];
        ctx->timeline.tracks.push_back(t);
    }
    ctx->timeline.duration = 10 * S;
    return ctx;
}

QColor at(const QImage& img, int x, int y) { return img.pixelColor(x, y); }
} // namespace

TEST(Compositing, BlendModes)
{
    Compositor comp;
    Clip grey = solid(0xFF808080);
    LayerLook l;
    l.blend = BlendMode::Multiply;
    setLook(grey, l);
    QImage img = comp.render(*ctxOf({{solid(0xFFFF0000)}, {grey}}), S, kCanvas);
    EXPECT_NEAR(at(img, 50, 50).red(), 128, 2) << "multiply darkens";
    EXPECT_EQ(at(img, 50, 50).green(), 0);

    l.blend = BlendMode::Screen;
    setLook(grey, l);
    img = comp.render(*ctxOf({{solid(0xFFFF0000)}, {grey}}), S, kCanvas);
    EXPECT_EQ(at(img, 50, 50).red(), 255) << "screen lightens";
    EXPECT_NEAR(at(img, 50, 50).green(), 128, 2);
}

TEST(Compositing, MasksFeatherInvertSubtract)
{
    Compositor comp;
    Clip red = solid(0xFFFF0000);
    LayerLook l;
    MaskRef m;
    m.uid = "m";
    l.masks = {m};
    setLook(red, l);
    red.props[maskPropertyName("m", "w")].value = 100; // centre 100x100 of the 200x100 canvas
    red.props[maskPropertyName("m", "h")].value = 100;
    QImage img = comp.render(*ctxOf({{red}}), S, kCanvas);
    EXPECT_EQ(at(img, 100, 50).red(), 255);
    EXPECT_EQ(at(img, 20, 50).red(), 0) << "outside the mask";

    red.props[maskPropertyName("m", "feather")].value = 20;
    img = comp.render(*ctxOf({{red}}), S, kCanvas);
    const int edge = at(img, 50, 50).red();
    EXPECT_GT(edge, 60);
    EXPECT_LT(edge, 200) << "feathered edge is partly transparent";

    l.masks[0].invert = true;
    setLook(red, l);
    red.props[maskPropertyName("m", "feather")].value = 0;
    img = comp.render(*ctxOf({{red}}), S, kCanvas);
    EXPECT_EQ(at(img, 100, 50).red(), 0);
    EXPECT_EQ(at(img, 20, 50).red(), 255) << "inverted";

    // Subtract an ellipse from a full rectangle mask.
    MaskRef full;
    full.uid = "a";
    MaskRef hole;
    hole.uid = "b";
    hole.shape = MaskRef::Shape::Ellipse;
    hole.mode = MaskRef::Mode::Subtract;
    l.masks = {full, hole};
    setLook(red, l);
    red.props.clear();
    red.props[maskPropertyName("b", "w")].value = 60;
    red.props[maskPropertyName("b", "h")].value = 60;
    img = comp.render(*ctxOf({{red}}), S, kCanvas);
    EXPECT_EQ(at(img, 100, 50).red(), 0) << "hole in the middle";
    EXPECT_EQ(at(img, 10, 10).red(), 255);
}

TEST(Compositing, LayerEffectsAndAdjustmentLayers)
{
    Compositor comp;
    // Vignette on a layer
    Clip grey = solid(0xFFC8C8C8);
    LayerLook l;
    l.effects = {effect("vignette")};
    setLook(grey, l);
    QImage img = comp.render(*ctxOf({{grey}}), S, kCanvas);
    EXPECT_LT(at(img, 1, 1).red(), at(img, 100, 50).red() - 40);

    // Adjustment layer desaturates everything below; masked to the left half.
    Clip adj;
    adj.id = "adj";
    adj.kind = ClipKind::Adjustment;
    adj.duration = 10 * S;
    LayerLook al;
    al.effects = {effect("colour", "c")};
    MaskRef m;
    m.uid = "m";
    al.masks = {m};
    setLook(adj, al);
    adj.props[effectPropertyName("c", "saturation")].value = 0;
    adj.props[maskPropertyName("m", "w")].value = 100;
    adj.props[maskPropertyName("m", "x")].value = -50; // left half
    img = comp.render(*ctxOf({{solid(0xFFFF0000)}, {adj}}), S, kCanvas);
    const QColor left = at(img, 40, 50), right = at(img, 160, 50);
    EXPECT_LE(std::abs(left.red() - left.green()), 2) << "left half is grey";
    EXPECT_EQ(right, QColor(255, 0, 0)) << "right half untouched";
}

TEST(Compositing, TrackMatte)
{
    Compositor comp;
    Clip red = solid(0xFFFF0000);
    LayerLook l;
    l.matte = MatteMode::Alpha;
    setLook(red, l);
    Clip circle = box(60, 60, 0xFFFFFFFF); // the matte (above), not drawn itself
    QImage img = comp.render(*ctxOf({{solid(0xFF0000FF)}, {red}, {circle}}), S, kCanvas);
    EXPECT_EQ(at(img, 100, 50), QColor(255, 0, 0)) << "red shows through the matte";
    EXPECT_EQ(at(img, 10, 50), QColor(0, 0, 255)) << "outside: the blue layer below";

    l.matte = MatteMode::AlphaInverted;
    setLook(red, l);
    img = comp.render(*ctxOf({{solid(0xFF0000FF)}, {red}, {circle}}), S, kCanvas);
    EXPECT_EQ(at(img, 100, 50), QColor(0, 0, 255));
    EXPECT_EQ(at(img, 10, 50), QColor(255, 0, 0));
}

TEST(Compositing, Transitions)
{
    Compositor comp;
    // A (red, 0-2 s) cuts to B (green, 2-4 s) with a 1 s dissolve on B.
    Clip a = solid(0xFFFF0000, 0, 2 * S);
    Clip b = solid(0xFF00FF00, 2 * S, 2 * S);
    LayerLook l;
    l.in = {"dissolve", S, 1};
    setLook(b, l);
    auto ctx = ctxOf({{a, b}});
    QImage img = comp.render(*ctx, 2 * S + S / 2, kCanvas);
    EXPECT_NEAR(at(img, 50, 50).red(), 128, 4);
    EXPECT_NEAR(at(img, 50, 50).green(), 128, 4);
    img = comp.render(*ctx, 3 * S + S / 2, kCanvas);
    EXPECT_EQ(at(img, 50, 50), QColor(0, 255, 0)) << "after the transition";

    // From nothing (no clip before): fades in over the black background.
    Clip solo = solid(0xFFFFFFFF, S, 3 * S);
    LayerLook fadeIn;
    fadeIn.in = {"dissolve", S, 1};
    fadeIn.out = {"slide", S, 1};
    setLook(solo, fadeIn);
    auto ctx2 = ctxOf({{solo}});
    EXPECT_NEAR(at(comp.render(*ctx2, S + S / 2, kCanvas), 50, 50).red(), 128, 4);
    // Out: slides away to the right in the last second (reverse of slide in).
    img = comp.render(*ctx2, 3 * S + S / 2, kCanvas);
    EXPECT_EQ(at(img, 20, 50).red(), 0) << "left part already uncovered";
    EXPECT_EQ(at(img, 180, 50).red(), 255);
}

TEST(Compositing, MotionBlurSmearsFastMovement)
{
    Compositor comp;
    Clip b = box(20, 100, 0xFFFFFFFF);
    Property px;
    px.keys = {{0, -100, Easing::linear()}, {S, 100, Easing::linear()}}; // 200 px per second = 8 px per frame
    b.props[prop::PosX] = px;
    auto edgeValues = [&](bool blur) {
        LayerLook l;
        l.motionBlur = blur;
        setLook(b, l);
        auto ctx = ctxOf({{b}});
        ctx->motionBlurSamples = 8;
        const QImage img = comp.render(*ctx, S / 2, kCanvas); // centre x = 100, edges at 90 and 110
        int partial = 0;
        for (int x = 80; x < 120; ++x) {
            const int v = at(img, x, 50).red();
            partial += v > 20 && v < 235;
        }
        return partial;
    };
    EXPECT_LE(edgeValues(false), 2) << "sharp edges without motion blur";
    EXPECT_GE(edgeValues(true), 4) << "blurred edges with motion blur";
}

TEST(Compositing, CameraDepthParallaxAndFocus)
{
    Compositor comp;
    Clip nearBox = box(40, 40, 0xFFFF0000);
    Clip farBox = box(40, 40, 0xFF00FF00);
    LayerLook l3d;
    l3d.is3D = true;
    setLook(nearBox, l3d);
    setLook(farBox, l3d);
    farBox.props[prop::PosZ].value = 1800; // twice the default camera distance -> half size

    auto ctx = ctxOf({{farBox}});
    const LayerState far = evaluateLayers(*ctx, S).first();
    EXPECT_NEAR(far.world.mapRect(far.content).width(), 20.0, 0.5);

    // Camera panned 100 px right: near layer moves 100 px left, far layer 50 px.
    Clip cam;
    cam.id = "cam";
    cam.kind = ClipKind::Camera;
    cam.duration = 10 * S;
    cam.props[prop::CamX].value = 100;
    ctx = ctxOf({{farBox}, {nearBox}, {cam}});
    const QVector<LayerState> ls = evaluateLayers(*ctx, S);
    ASSERT_EQ(ls.size(), 2) << "the camera is not drawn";
    EXPECT_NEAR(ls[1].world.map(QPointF(0, 0)).x(), 0.0, 0.5);  // 100 - 100
    EXPECT_NEAR(ls[0].world.map(QPointF(0, 0)).x(), 50.0, 0.5); // 100 - 50

    // Depth of field: with aperture, the far layer gets blurred, the near one not.
    cam.props[prop::CamAperture].value = 50;
    ctx = ctxOf({{farBox}, {nearBox}, {cam}});
    const QVector<LayerState> dof = evaluateLayers(*ctx, S);
    EXPECT_GT(dof[0].depthBlur, 5.0);
    EXPECT_NEAR(dof[1].depthBlur, 0.0, 1e-9);
    const QImage img = comp.render(*ctx, S, kCanvas);
    const int g = at(img, 50, 50).green();
    EXPECT_GT(g, 20) << "far layer still visible";
    EXPECT_LT(g, 200) << "but strongly blurred (20 px box, 30 px blur)";
}

TEST(Compositing, FiveLayersTwoEffectsAtHalfResolution)
{
    // Phase 5 criterion: 5 layers + 2 effects at 1/2 preview of 1080p.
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
    ctx->media.insert("hd", v);
    QVector<QVector<Clip>> tracks;
    Clip video;
    video.id = "video";
    video.mediaId = "hd";
    video.duration = 4 * S;
    LayerLook vl;
    vl.effects = {effect("colour", "cc")};
    setLook(video, vl);
    video.props[effectPropertyName("cc", "saturation")].value = 130;
    tracks.push_back({video});
    for (int i = 0; i < 2; ++i) {
        Clip t;
        t.id = QStringLiteral("text%1").arg(i);
        t.kind = ClipKind::Text;
        TextStyle ts;
        ts.text = i ? QStringLiteral("SUMMER SALE") : QStringLiteral("50% off everything");
        ts.in.type = TextAnimation::Type::Pop;
        t.content = ts.toJson();
        t.duration = 4 * S;
        t.props[prop::PosY].value = i ? -250 : 250;
        if (i == 1) {
            LayerLook tl;
            tl.effects = {effect("glow", "g")};
            setLook(t, tl);
        }
        tracks.push_back({t});
    }
    Clip shapeClip = box(500, 140, 0xCC3D8BFD);
    shapeClip.props[prop::PosX].value = -600;
    tracks.push_back({shapeClip});
    Clip logo = box(200, 200, 0xFFFFC107);
    logo.props[prop::Rotation].keys = {{0, 0, Easing::linear()}, {4 * S, 360, Easing::linear()}};
    tracks.push_back({logo});
    auto c = std::make_shared<RenderContext>(*ctxOf(tracks));
    c->canvas = ctx->canvas;
    c->fps = ctx->fps;
    c->media = ctx->media;

    Compositor comp;
    comp.render(*c, 0, QSize(960, 540)); // warm up
    QElapsedTimer timer;
    timer.start();
    const int frames = 30;
    for (int f = 0; f < frames; ++f)
        comp.render(*c, time::frameToFlicks(f + 15, {30, 1}), QSize(960, 540));
    const double ms = double(timer.elapsed()) / frames;
    std::cout << "[ perf ] 5 layers + 2 effects at 960x540: " << ms << " ms per frame\n";
    EXPECT_LT(ms, 40.0) << "preview must stay responsive (frame cache covers the rest)";
}

TEST(Compositing, ThreeDLayersDrawNearestInFront)
{
    Compositor comp;
    LayerLook threeD;
    threeD.is3D = true;
    // Bottom track: blue, near the camera. Top track: red, farther away.
    Clip blue = box(60, 60, 0xFF0000FF);
    setLook(blue, threeD);
    blue.props[prop::PosZ].value = -400;
    Clip red = box(60, 60, 0xFFFF0000);
    setLook(red, threeD);
    red.props[prop::PosZ].setKey(0, 0);
    red.props[prop::PosZ].setKey(4 * S, -800); // flies towards the camera, passes blue at 2 s
    for (Keyframe& k : red.props[prop::PosZ].keys)
        k.out = Easing::linear();
    QImage img = comp.render(*ctxOf({{blue}, {red}}), S, kCanvas);
    EXPECT_EQ(at(img, 100, 50).blue(), 255) << "blue is nearer: in front although its track is lower";
    EXPECT_EQ(at(img, 100, 50).red(), 0);
    img = comp.render(*ctxOf({{blue}, {red}}), 3 * S, kCanvas);
    EXPECT_EQ(at(img, 100, 50).red(), 255) << "red came closer: now in front";

    // A 2D layer on top stays on top of every 3D layer.
    Clip green = box(20, 20, 0xFF00FF00);
    img = comp.render(*ctxOf({{blue}, {red}, {green}}), S, kCanvas);
    EXPECT_EQ(at(img, 100, 50).green(), 255);
    // ...and a 2D layer below stays below.
    img = comp.render(*ctxOf({{green}, {blue}, {red}}), S, kCanvas);
    EXPECT_EQ(at(img, 100, 50).blue(), 255);

    // A track matte pair keeps its order (the matte is the layer above).
    LayerLook matted = threeD;
    matted.matte = MatteMode::Alpha;
    Clip m = blue;
    setLook(m, matted);
    const auto layers = evaluateLayers(*ctxOf({{m}, {red}}), S);
    ASSERT_EQ(layers.size(), 2);
    EXPECT_EQ(layers[0].clip->id, m.id) << "matte pair not re-ordered";
}
