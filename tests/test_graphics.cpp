// Phase 8 part 2: particles, advanced typography and camera moves.

#include "Compositor.h"
#include "LayerContent.h"
#include "Layers.h"
#include "MotionPresets.h"
#include "Particles.h"
#include "Project.h"
#include "ProjectStore.h"
#include "RenderContext.h"
#include "TemplateEngine.h"
#include "TimelineCommands.h"

#include <QDir>
#include <QJsonDocument>
#include <QPainter>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

std::shared_ptr<RenderContext> ctxWith(const Clip& c, QSize canvas = {640, 360})
{
    auto ctx = std::make_shared<RenderContext>();
    ctx->canvas = canvas;
    ctx->fps = {30, 1};
    Track t;
    t.id = "v1";
    t.type = TrackType::Video;
    t.clips = {c};
    ctx->timeline.tracks = {t};
    ctx->timeline.duration = c.end();
    return ctx;
}

Clip layer(ClipKind kind, const QJsonObject& content, Flicks dur = 10 * S)
{
    Clip c;
    c.id = Timeline::newId();
    c.kind = kind;
    c.content = content;
    c.duration = dur;
    return c;
}

int litPixels(const QImage& img, int threshold = 40)
{
    int n = 0;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            n += std::max({c.red(), c.green(), c.blue()}) > threshold;
        }
    return n;
}
} // namespace

TEST(Particles, ClosedFormPhysics)
{
    ParticleStyle s;
    s.emitter = ParticleStyle::Emitter::Point;
    s.rate = 1;
    s.life = 10;
    s.lifeVar = 0;
    s.speed = 100;
    s.speedVar = 0;
    s.direction = 0;
    s.spread = 0;
    s.sizeVar = 0;
    s.opacityEnd = 100;
    QVector<Particle> ps = simulateParticles(s, 2.0);
    ASSERT_FALSE(ps.isEmpty());
    // Particle 0 (born at 0) has travelled 100 px/s x 2 s to the right.
    auto byIndex = [](const QVector<Particle>& v, int i) {
        for (const Particle& p : v)
            if (p.index == i)
                return p;
        return Particle{};
    };
    EXPECT_NEAR(byIndex(ps, 0).pos.x(), 200.0, 1e-6);
    EXPECT_NEAR(byIndex(ps, 0).pos.y(), 0.0, 1e-6);
    EXPECT_NEAR(byIndex(ps, 1).pos.x(), 100.0, 1e-6) << "born 1 s later";

    s.speed = 0;
    s.gravity = 100; // falls: y = g t^2 / 2
    EXPECT_NEAR(byIndex(simulateParticles(s, 2.0), 0).pos.y(), 200.0, 1e-6);
    s.drag = 2; // terminal velocity g / k = 50 px/s
    const QVector<Particle> late = simulateParticles(s, 9.0);
    EXPECT_NEAR(byIndex(late, 0).velocity.y(), 50.0, 0.01);

    // Deterministic: same time, same particles (scrubbing / export match).
    ParticleStyle conf = particlePreset("confetti", 1920, 1080);
    const QVector<Particle> a = simulateParticles(conf, 3.3), b = simulateParticles(conf, 3.3);
    ASSERT_EQ(a.size(), b.size());
    for (int i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].pos, b[i].pos);
        EXPECT_EQ(a[i].color, b[i].color);
    }
    // A different seed gives a different pattern.
    ParticleStyle other = conf;
    other.seed = 2;
    EXPECT_NE(simulateParticles(other, 3.3).first().pos, a.first().pos);
}

TEST(Particles, CountsBurstAndPrewarm)
{
    ParticleStyle s;
    s.rate = 50;
    s.life = 2;
    s.lifeVar = 0;
    s.opacityEnd = 100;
    EXPECT_NEAR(simulateParticles(s, 5.0).size(), 100, 2) << "rate x life particles alive";
    EXPECT_NEAR(simulateParticles(s, 0.5).size(), 25, 2);
    s.prewarm = true;
    EXPECT_NEAR(simulateParticles(s, 0.0).size(), 100, 2) << "prewarm: full from the first frame";
    ParticleStyle b;
    b.rate = 0;
    b.burst = 30;
    b.life = 1;
    b.lifeVar = 0;
    b.opacityEnd = 100;
    EXPECT_EQ(simulateParticles(b, 0.5).size(), 30);
    EXPECT_EQ(simulateParticles(b, 1.5).size(), 0) << "burst is over";
}

TEST(Particles, PresetsScaleToTheCanvasAndRender)
{
    ASSERT_GE(particlePresets().size(), 9);
    bool ok = false;
    const ParticleStyle hd = particlePreset("snow", 1920, 1080, &ok);
    ASSERT_TRUE(ok);
    const ParticleStyle vertical = particlePreset("snow", 1080, 1920);
    EXPECT_NEAR(vertical.emitterWidth, hd.emitterWidth * 1080.0 / 1920.0, 1e-6);
    EXPECT_NEAR(vertical.originY, hd.originY * 1920.0 / 1080.0, 1e-6) << "still at the top";
    EXPECT_FALSE(particlePreset("no-such", 100, 100, &ok).preset.size() && ok);

    Compositor comp;
    for (const ParticlePreset& p : particlePresets()) {
        const Clip c = layer(ClipKind::Particles, particlePreset(p.id, 640, 360).toJson());
        const auto ctx = ctxWith(c);
        const QImage img = comp.render(*ctx, S, {640, 360});
        EXPECT_GT(litPixels(img), 20) << p.id.toStdString() << " draws something at 1 s";
        EXPECT_EQ(img, comp.render(*ctx, S, {640, 360})) << p.id.toStdString() << " renders identically";
    }
}

TEST(Particles, SavedWithTheProject)
{
    QTemporaryDir dir;
    const QString file = dir.filePath("p.mfproj");
    Project p;
    const QString id = timeline_ops::addGenerated(p, ClipKind::Particles, particlePreset("embers", 1920, 1080).toJson(), 0, 3 * S);
    ASSERT_FALSE(id.isEmpty());
    QString saveError;
    ASSERT_TRUE(ProjectStore::save(p, file, SaveOptions{}, &saveError)) << saveError.toStdString();
    Project q;
    ASSERT_TRUE(ProjectStore::load(q, file).ok);
    const Clip* c = q.timeline()->findClip(id);
    ASSERT_TRUE(c);
    EXPECT_EQ(c->kind, ClipKind::Particles);
    EXPECT_EQ(ParticleStyle::fromJson(c->content), particlePreset("embers", 1920, 1080));
}

TEST(Typography, GradientFill)
{
    TextStyle ts;
    ts.text = "IIIIIIII";
    ts.size = 120;
    ts.weight = 900;
    ts.fill = 0xFFFF0000;
    ts.fill2 = 0xFF0000FF;
    ts.gradientAngle = 0; // left (red) to right (blue)
    const Clip c = layer(ClipKind::Text, ts.toJson());
    Compositor comp;
    const QImage img = comp.render(*ctxWith(c), S, {640, 360});
    // Average colour of lit pixels in the left and right thirds.
    auto avg = [&](int x0, int x1) {
        double r = 0, b = 0;
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = x0; x < x1; ++x) {
                const QColor q = img.pixelColor(x, y);
                if (q.red() + q.blue() > 120) {
                    r += q.red();
                    b += q.blue();
                    ++n;
                }
            }
        return std::pair{r / std::max(1, n), b / std::max(1, n)};
    };
    const auto [lr, lb] = avg(0, 280);
    const auto [rr, rb] = avg(360, 640);
    EXPECT_GT(lr, lb) << "left side is red";
    EXPECT_GT(rb, rr) << "right side is blue";
    // Plain text JSON doesn't gain the new keys (older projects unchanged).
    TextStyle plain;
    EXPECT_FALSE(plain.toJson().contains("fill2"));
    EXPECT_FALSE(plain.toJson().contains("pathType"));
    EXPECT_EQ(TextStyle::fromJson(ts.toJson()), ts);
}

TEST(Typography, TextOnArcAndWave)
{
    TextStyle ts;
    ts.text = "CIRCULAR TEXT ON A PATH";
    ts.size = 60;
    const QRectF straight = textBounds(ts, 0, 0);
    ts.pathType = 1;
    ts.pathRadius = 400;
    const QRectF arc = textBounds(ts, 0, 0);
    EXPECT_GT(arc.height(), straight.height() * 2) << "the ends bend down around the circle";
    EXPECT_LT(arc.width(), straight.width()) << "an arch is narrower than the straight line";
    // First character: positive radius arches (ends lower), negative smiles (ends higher).
    const auto layout = layoutText(ts, 0);
    const QPointF first = layout->chars.first().bounds.center();
    EXPECT_GT(textPathTransform(ts, first, 0).map(first).y(), first.y());
    ts.pathRadius = -400;
    EXPECT_LT(textPathTransform(ts, first, 0).map(first).y(), first.y());
    // Wave: the path offset moves characters along the wave.
    ts.pathType = 2;
    ts.waveAmplitude = 40;
    ts.waveLength = 300;
    const QPointF a = textPathTransform(ts, first, 0).map(first);
    const QPointF b = textPathTransform(ts, first, 75).map(first);
    EXPECT_NE(a.y(), b.y());
    // Renders and the layer bounds include the curve.
    const Clip c = layer(ClipKind::Text, ts.toJson());
    Compositor comp;
    EXPECT_GT(litPixels(comp.render(*ctxWith(c, {1280, 720}), S, {1280, 720})), 500);
    EXPECT_GE(contentRect(*ctxWith(c), c, S).height(), textBounds(ts, 0, 0).height());
}

TEST(Typography, ScrambleAndGlitchAnimations)
{
    TextStyle ts;
    ts.text = "DECODE";
    ts.size = 100;
    ts.weight = 900;
    TextStyle animated = ts;
    animated.in.type = TextAnimation::Type::Scramble;
    animated.in.duration = 0.6;
    animated.in.stagger = 0.05;
    Compositor comp;
    const QImage finalPlain = comp.render(*ctxWith(layer(ClipKind::Text, ts.toJson())), 3 * S, {640, 360});
    const auto ctx = ctxWith(layer(ClipKind::Text, animated.toJson()));
    EXPECT_NE(comp.render(*ctx, S / 5, {640, 360}), finalPlain) << "scrambled while decoding";
    EXPECT_EQ(comp.render(*ctx, 3 * S, {640, 360}), finalPlain) << "the real text once decoded";
    EXPECT_EQ(TextAnimation::fromJson(animated.in.toJson()).type, TextAnimation::Type::Scramble);

    TextStyle glitch = ts;
    glitch.in.type = TextAnimation::Type::Glitch;
    glitch.in.duration = 1.0;
    glitch.in.unit = TextAnimation::Unit::Line;
    const QImage mid = comp.render(*ctxWith(layer(ClipKind::Text, glitch.toJson())), S / 3, {640, 360});
    int cyan = 0;
    for (int y = 0; y < mid.height(); ++y)
        for (int x = 0; x < mid.width(); ++x) {
            const QColor q = mid.pixelColor(x, y);
            cyan += q.blue() > 150 && q.green() > 150 && q.red() < 120;
        }
    EXPECT_GT(cyan, 20) << "colour-split fringes while glitching";
}

TEST(CameraMoves, PresetsWriteCameraKeyframes)
{
    Clip cam;
    cam.kind = ClipKind::Camera;
    cam.duration = 4 * S;
    const QSizeF canvas(1920, 1080);
    int cameraPresets = 0;
    for (const MotionPreset& p : motionPresets())
        cameraPresets += p.camera;
    EXPECT_GE(cameraPresets, 8);
    ASSERT_TRUE(applyMotionPreset(cam, "cam-dolly-in", canvas));
    EXPECT_EQ(cam.value(prop::CamZ, 0), 0.0);
    EXPECT_GT(cam.value(prop::CamZ, 4 * S), 400.0);
    ASSERT_TRUE(applyMotionPreset(cam, "cam-truck-left", canvas));
    EXPECT_FALSE(cam.props.contains(prop::CamZ)) << "previous camera move replaced";
    EXPECT_LT(cam.value(prop::CamX, 4 * S), -100.0);
    ASSERT_TRUE(applyMotionPreset(cam, "cam-rack-focus", canvas));
    EXPECT_GT(cam.value(prop::CamAperture, 0), 0.0);
    EXPECT_LT(cam.value(prop::CamFocus, 0), cam.value(prop::CamFocus, 4 * S));
    ASSERT_TRUE(applyMotionPreset(cam, "cam-handheld", canvas));
    EXPECT_GE(cam.props.value(prop::CamX).keys.size(), 20) << "steady handheld motion";
    ASSERT_TRUE(applyMotionPreset(cam, "cam-none", canvas));
    EXPECT_FALSE(cam.props.contains(prop::CamX));

    Clip logo;
    logo.duration = 3 * S;
    ASSERT_TRUE(applyMotionPreset(logo, "shake", canvas));
    EXPECT_NE(logo.value(prop::PosX, S / 10), 0.0) << "shakes at the start";
    EXPECT_EQ(logo.value(prop::PosX, 2 * S), 0.0) << "settles";
}

TEST(Templates, ParticleLayers)
{
    const QJsonObject json = QJsonDocument::fromJson(R"({
        "format": "MotionForgeTemplate", "version": 1, "id": "party", "name": "Party",
        "canvas": { "width": 1920, "height": 1080 },
        "slots": [ { "id": "title", "type": "text", "default": "Party!" },
                   { "id": "accent", "type": "color", "default": "#ffff00ff" } ],
        "sections": [ { "duration": 3, "layers": [
            { "kind": "particles", "layer": 1, "preset": "confetti",
              "particles": { "rate": 20, "size": 40, "colors": ["{{accent}}", "#ffffffff"] } },
            { "kind": "text", "layer": 2, "text": "{{title}}" } ] } ] })").object();
    QString err;
    const TemplateDef t = TemplateDef::fromJson(json, &err);
    ASSERT_TRUE(err.isEmpty()) << err.toStdString();
    Project p;
    ProjectSettings ps = p.settings();
    ps.width = 960;
    ps.height = 540; // half size: pixel values scale by 0.5
    p.setSettings(ps);
    const GeneratorResult r = generateVideo(t, {}, p, nullptr);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    const Clip* particles = nullptr;
    for (const Track& tr : r.tracks)
        for (const Clip& c : tr.clips)
            if (c.kind == ClipKind::Particles)
                particles = &c;
    ASSERT_TRUE(particles);
    const ParticleStyle s = ParticleStyle::fromJson(particles->content);
    EXPECT_EQ(s.preset, "confetti");
    EXPECT_EQ(s.rate, 20);
    EXPECT_NEAR(s.size, 20, 1e-9) << "template pixels scaled to the canvas";
    ASSERT_EQ(s.colors.size(), 2);
    EXPECT_EQ(s.colors[0], 0xFFFF00FFu) << "colour slot substituted";
}

TEST(Screenshots, GraphicsContactSheet)
{
    const QString out = qEnvironmentVariable("MF_SCREENSHOTS");
    if (out.isEmpty())
        GTEST_SKIP() << "set MF_SCREENSHOTS=<folder> to capture screenshots";
    const QSize cell(480, 270);
    QVector<std::pair<QString, QImage>> tiles;
    Compositor comp;
    Clip bg = layer(ClipKind::Solid, SolidStyle{0xFF101622}.toJson());
    for (const ParticlePreset& p : particlePresets()) {
        const Clip c = layer(ClipKind::Particles, particlePreset(p.id, cell.width(), cell.height()).toJson());
        auto ctx = std::make_shared<RenderContext>(*ctxWith(c, cell));
        Track back;
        back.id = "v0";
        back.type = TrackType::Video;
        back.clips = {bg};
        ctx->timeline.tracks.prepend(back);
        tiles.push_back({p.name, comp.render(*ctx, p.id == "burst" ? S / 3 : 2 * S, cell)});
    }
    auto textTile = [&](const QString& name, TextStyle ts, Flicks t) {
        auto ctx = std::make_shared<RenderContext>(*ctxWith(layer(ClipKind::Text, ts.toJson()), cell));
        Track back;
        back.id = "v0";
        back.type = TrackType::Video;
        back.clips = {bg};
        ctx->timeline.tracks.prepend(back);
        tiles.push_back({name, comp.render(*ctx, t, cell)});
    };
    TextStyle g;
    g.text = "GRADIENT";
    g.size = 80;
    g.weight = 900;
    g.fill = 0xFFFFD166;
    g.fill2 = 0xFFFF4D6D;
    textTile("Gradient", g, S);
    TextStyle arc = g;
    arc.text = "TEXT ON AN ARC";
    arc.size = 44;
    arc.pathType = 1;
    arc.pathRadius = 220;
    arc.fill2 = 0xFF7FDBFF;
    textTile("Arc", arc, S);
    TextStyle wave = arc;
    wave.text = "MAKING WAVES";
    wave.pathType = 2;
    wave.waveAmplitude = 22;
    wave.waveLength = 260;
    textTile("Wave", wave, S);
    TextStyle gl = g;
    gl.text = "GLITCH";
    gl.fill2 = 0;
    gl.fill = 0xFFFFFFFF;
    gl.in.type = TextAnimation::Type::Glitch;
    gl.in.unit = TextAnimation::Unit::Character;
    gl.in.duration = 1.0;
    textTile("Glitch (mid)", gl, S / 3);
    TextStyle sc = gl;
    sc.text = "SCRAMBLE";
    sc.in.type = TextAnimation::Type::Scramble;
    sc.in.duration = 0.8;
    sc.in.stagger = 0.08;
    textTile("Scramble (mid)", sc, S / 2);

    const int cols = 4;
    QImage sheet(cols * cell.width(), int((tiles.size() + cols - 1) / cols) * cell.height(), QImage::Format_RGB32);
    sheet.fill(Qt::black);
    QPainter p(&sheet);
    for (int i = 0; i < tiles.size(); ++i) {
        const QPoint at((i % cols) * cell.width(), (i / cols) * cell.height());
        p.drawImage(at, tiles[i].second);
        p.setPen(Qt::white);
        p.drawText(at + QPoint(8, 18), tiles[i].first);
        p.setPen(QColor(60, 60, 60));
        p.drawRect(QRect(at, cell).adjusted(0, 0, -1, -1));
    }
    p.end();
    sheet.save(QDir(out).filePath("graphics_sheet.png"));
}
