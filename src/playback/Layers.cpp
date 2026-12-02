#include "Layers.h"

#include "MotionPath.h"
#include "Particles.h"

#include <QFontMetricsF>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <QTextBoundaryFinder>
#include <QTextLayout>

#include <QJsonDocument>

#include <cmath>
#include <optional>
#include <numbers>

namespace mf {

// ================================================================ geometry
QTransform localTransform(const Clip& c, Flicks t)
{
    QTransform m;
    const QPointF pos = layerPosition(c, t); // follows the motion path when there is one
    m.translate(pos.x(), pos.y());
    double rot = c.value(prop::Rotation, t);
    if (c.value(prop::AutoOrient, t) >= 0.5)
        rot += pathAngle(c, t);
    m.rotate(rot);
    m.scale(c.value(prop::ScaleX, t) / 100.0, c.value(prop::ScaleY, t) / 100.0);
    m.translate(-c.value(prop::AnchorX, t), -c.value(prop::AnchorY, t));
    return m;
}

QPainterPath maskPointsPath(const QVector<MaskPoint>& pts)
{
    QPainterPath path;
    if (pts.size() < 2)
        return path;
    path.moveTo(pts.first().p);
    const int n = int(pts.size());
    for (int i = 1; i <= n; ++i) {
        const MaskPoint& a = pts[i - 1];
        const MaskPoint& b = pts[i % n];
        if (a.out.isNull() && b.in.isNull())
            path.lineTo(b.p);
        else
            path.cubicTo(a.p + a.out, b.p + b.in, b.p);
    }
    path.closeSubpath();
    return path;
}

QRectF contentRect(const RenderContext& ctx, const Clip& c, Flicks t)
{
    const QSizeF canvas = ctx.canvas;
    QSizeF size;
    switch (c.kind) {
    case ClipKind::Media: {
        const auto it = ctx.media.constFind(c.mediaId);
        QSizeF native = it != ctx.media.constEnd() && it->width > 0 ? QSizeF(it->width, it->height) : canvas;
        size = native.scaled(canvas, Qt::KeepAspectRatio); // media is fitted to the canvas
        break;
    }
    case ClipKind::Text: {
        const TextStyle style = TextStyle::fromJson(c.content);
        const QRectF b = textBounds(style, c.value(prop::Tracking, t), c.value(prop::PathOffset, t));
        // Symmetric around the layer origin so the anchor stays centred.
        size = QSizeF(2 * std::max(std::abs(b.left()), std::abs(b.right())),
                      2 * std::max(std::abs(b.top()), std::abs(b.bottom())));
        break;
    }
    case ClipKind::Shape: {
        const ShapeStyle s = ShapeStyle::fromJson(c.content);
        size = QSizeF(s.width, s.height);
        break;
    }
    case ClipKind::Solid:
    case ClipKind::Adjustment:
    case ClipKind::Camera:
    case ClipKind::Particles:
        size = canvas;
        break;
    }
    return QRectF(-size.width() / 2, -size.height() / 2, size.width(), size.height());
}

LayerIndex indexLayers(const RenderContext& ctx, Flicks t)
{
    LayerIndex idx;
    for (const Track& tr : ctx.timeline.tracks) {
        if (tr.type != TrackType::Video)
            continue;
        for (const Clip& c : tr.clips)
            idx.byId.insert(c.id, &c);
        // Topmost visible camera covering t wins.
        if (!tr.hidden)
            if (const Clip* c = clipAt(tr, t); c && c->enabled && c->kind == ClipKind::Camera)
                idx.camera = c;
    }
    return idx;
}

bool evaluateClip(const RenderContext& ctx, const QString& trackId, const Clip& clip, Flicks t,
                  const LayerIndex& index, LayerState* out)
{
    const Clip* c = &clip;
    if (c->kind == ClipKind::Camera)
        return false;
    LayerState s;
    s.clip = c;
    s.trackId = trackId;
    const LayerLook look = LayerLook::fromJson(c->look);
    // Parent chain (guarded against cycles from damaged files).
    QTransform world = localTransform(*c, t);
    double depth = look.is3D ? c->value(prop::PosZ, t) : 0.0;
    const Clip* parent = index.byId.value(c->parentId, nullptr);
    for (int d = 0; parent && d < 32; ++d) {
        world = world * localTransform(*parent, t);
        if (look.is3D)
            depth += parent->value(prop::PosZ, t);
        parent = index.byId.value(parent->parentId, nullptr);
    }
    if (look.is3D) {
        // 2.5D camera: perspective scale by depth, panned by the camera.
        const Clip* cam = index.camera;
        auto camVal = [&](const QString& name) { return cam ? cam->value(name, t) : prop::defaultValue(name); };
        const double zoom = std::max(1.0, camVal(prop::CamZoom));
        const double dz = zoom + depth - camVal(prop::CamZ);
        if (dz < 1.0)
            return false; // behind the camera
        const double k = zoom / dz;
        s.distance = dz;
        world = world * QTransform::fromTranslate(-camVal(prop::CamX), -camVal(prop::CamY)) *
                QTransform::fromScale(k, k);
        s.is3D = true;
        const double aperture = camVal(prop::CamAperture);
        if (aperture > 0) {
            const double focus = std::max(1.0, camVal(prop::CamFocus));
            s.depthBlur = aperture / 100.0 * std::abs(dz - focus) / focus * 60.0;
        }
    }
    const QTransform centre = QTransform::fromTranslate(ctx.canvas.width() / 2.0, ctx.canvas.height() / 2.0);
    s.world = world * centre;
    s.content = contentRect(ctx, *c, t);
    const double l = c->value(prop::CropL, t) / 100.0, r = c->value(prop::CropR, t) / 100.0;
    const double tp = c->value(prop::CropT, t) / 100.0, b = c->value(prop::CropB, t) / 100.0;
    const QRectF& cr = s.content;
    s.visible = QRectF(cr.left() + cr.width() * l, cr.top() + cr.height() * tp,
                       cr.width() * std::max(0.0, 1.0 - l - r), cr.height() * std::max(0.0, 1.0 - tp - b));
    s.opacity = std::clamp(c->value(prop::Opacity, t) / 100.0, 0.0, 1.0);
    if (s.opacity <= 0.0 || s.visible.isEmpty())
        return false;
    *out = s;
    return true;
}

QVector<LayerState> evaluateLayers(const RenderContext& ctx, Flicks t)
{
    const LayerIndex idx = indexLayers(ctx, t);
    QVector<LayerState> out;
    bool nextIsMatteSource = false;
    for (const Track& tr : ctx.timeline.tracks) {
        if (tr.type != TrackType::Video || tr.hidden)
            continue;
        const Clip* c = clipAt(tr, t);
        if (!c || !c->enabled)
            continue;
        LayerState s;
        if (evaluateClip(ctx, tr.id, *c, t, idx, &s)) {
            const LayerLook look = LayerLook::fromJson(c->look);
            // A track matte uses the layer directly above: both stay in place.
            s.fixedOrder = c->kind == ClipKind::Adjustment || look.matte != MatteMode::None || nextIsMatteSource;
            nextIsMatteSource = look.matte != MatteMode::None;
            out.push_back(s);
        }
    }
    // 3D layers next to each other are drawn far to near (the camera sees the
    // nearest in front, whatever the track order). 2D layers, adjustment
    // layers and matte pairs keep their place and separate the groups.
    for (qsizetype a = 0; a < out.size();) {
        if (!out[a].is3D || out[a].fixedOrder) {
            ++a;
            continue;
        }
        qsizetype b = a;
        while (b < out.size() && out[b].is3D && !out[b].fixedOrder)
            ++b;
        std::stable_sort(out.begin() + a, out.begin() + b,
                         [](const LayerState& x, const LayerState& y) { return x.distance > y.distance; });
        a = b;
    }
    return out;
}

// =================================================================== text
namespace {
QFont makeFont(const TextStyle& s)
{
    QFont f(s.family);
    f.setPixelSize(std::max(1, int(std::lround(s.size))));
    f.setWeight(QFont::Weight(s.weight));
    f.setItalic(s.italic);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

std::shared_ptr<TextLayoutResult> buildLayout(const TextStyle& style, double tracking)
{
    auto res = std::make_shared<TextLayoutResult>();
    const QFont font = makeFont(style);
    const QFontMetricsF fm(font);
    const double lineHeight = style.size * style.lineSpacing;
    const QStringList lines = style.text.split(QLatin1Char('\n'));

    struct LineData {
        double width = 0;
        QVector<TextElement> chars;
        QVector<TextElement> words;
        TextElement line;
    };
    QVector<LineData> data;
    int charIndex = 0, wordIndex = 0;
    for (int li = 0; li < lines.size(); ++li) {
        LineData ld;
        const QString text = lines[li];
        QTextLayout layout(text, font);
        layout.beginLayout();
        QTextLine tl = layout.createLine();
        if (tl.isValid())
            tl.setLineWidth(1e7);
        layout.endLayout();
        const double baseline = li * lineHeight + fm.ascent();

        // Grapheme clusters (so combining marks / Sinhala vowel signs stay
        // attached to their base letter).
        QTextBoundaryFinder bf(QTextBoundaryFinder::Grapheme, text);
        int start = 0, graphemeInLine = 0;
        bool inWord = false;
        TextElement word;
        auto flushWord = [&] {
            if (inWord) {
                word.bounds = word.path.boundingRect();
                ld.words.push_back(word);
                ++wordIndex;
            }
            word = TextElement();
            inWord = false;
        };
        while (start < text.size()) {
            int end = bf.toNextBoundary();
            if (end < 0)
                end = int(text.size());
            const QString g = text.mid(start, end - start);
            const double x = (tl.isValid() ? tl.cursorToX(start) : 0.0) + tracking * graphemeInLine;
            if (g.trimmed().isEmpty()) {
                flushWord();
            } else {
                TextElement ch;
                ch.path.addText(QPointF(x, baseline), font, g);
                ch.bounds = ch.path.boundingRect();
                ch.charIndex = charIndex++;
                ch.wordIndex = wordIndex;
                ch.lineIndex = li;
                if (!inWord) {
                    word.charIndex = ch.charIndex;
                    word.wordIndex = wordIndex;
                    word.lineIndex = li;
                    inWord = true;
                }
                word.path.addPath(ch.path);
                ld.line.path.addPath(ch.path);
                ld.chars.push_back(ch);
            }
            ++graphemeInLine;
            start = end;
        }
        flushWord();
        const double natural = tl.isValid() ? tl.naturalTextWidth() : 0.0;
        ld.width = natural + tracking * std::max(0, graphemeInLine - 1);
        ld.line.lineIndex = li;
        ld.line.charIndex = ld.chars.isEmpty() ? charIndex : ld.chars.first().charIndex;
        ld.line.wordIndex = ld.words.isEmpty() ? wordIndex : ld.words.first().wordIndex;
        data.push_back(ld);
    }

    // Align lines and centre the whole block on (0, 0).
    double maxWidth = 0;
    for (const LineData& ld : data)
        maxWidth = std::max(maxWidth, ld.width);
    const double totalHeight = lines.size() * lineHeight;
    for (LineData& ld : data) {
        const double ax = style.align == 0 ? 0.0 : style.align == 2 ? maxWidth - ld.width : (maxWidth - ld.width) / 2;
        const QTransform shift = QTransform::fromTranslate(ax - maxWidth / 2, -totalHeight / 2);
        auto move = [&](TextElement& e) {
            e.path = shift.map(e.path);
            e.bounds = e.path.boundingRect();
        };
        for (TextElement& e : ld.chars) { move(e); res->chars.push_back(e); }
        for (TextElement& e : ld.words) { move(e); res->words.push_back(e); }
        move(ld.line);
        res->lines.push_back(ld.line);
    }
    res->charCount = int(res->chars.size());
    res->wordCount = int(res->words.size());
    res->lineCount = int(res->lines.size());
    res->bounds = QRectF(-maxWidth / 2, -totalHeight / 2, std::max(1.0, maxWidth), std::max(1.0, totalHeight));
    return res;
}
} // namespace

std::shared_ptr<const TextLayoutResult> layoutText(const TextStyle& style, double tracking)
{
    static QMutex mutex;
    static QHash<QString, std::shared_ptr<const TextLayoutResult>> cache;
    TextStyle key = style;
    key.in = {};
    key.out = {};
    const QString k = QString::fromUtf8(QJsonDocument(key.toJson()).toJson(QJsonDocument::Compact)) +
                      QString::number(tracking, 'f', 2);
    {
        QMutexLocker lock(&mutex);
        if (auto it = cache.constFind(k); it != cache.constEnd())
            return it.value();
    }
    auto res = buildLayout(style, tracking);
    QMutexLocker lock(&mutex);
    if (cache.size() > 256)
        cache.clear(); // bounded; layouts are cheap to rebuild
    cache.insert(k, res);
    return res;
}

UnitState evaluateTextAnimation(const TextAnimation& a, bool isIn, int unitIndex, int unitCount, double localSec,
                                double clipSec, double fontSize)
{
    UnitState s;
    if (a.type == TextAnimation::Type::None || unitCount <= 0)
        return s;
    // Order in which units start.
    int rank = unitIndex;
    switch (a.order) {
    case TextAnimation::Order::Forward: break;
    case TextAnimation::Order::Backward: rank = unitCount - 1 - unitIndex; break;
    case TextAnimation::Order::FromCentre:
        rank = int(std::lround(std::abs(unitIndex - (unitCount - 1) / 2.0)));
        break;
    case TextAnimation::Order::Random: {
        // Deterministic shuffle so every render looks the same.
        quint32 h = quint32(unitIndex) * 2654435761u ^ quint32(unitCount) * 40503u;
        h ^= h >> 13;
        rank = int(h % quint32(unitCount));
        break;
    }
    }
    const double total = a.totalSeconds(unitCount);
    const double start = isIn ? rank * a.stagger : (clipSec - total) + rank * a.stagger;
    const double raw = std::clamp((localSec - start) / a.duration, 0.0, 1.0);
    const bool steps = a.type == TextAnimation::Type::Typewriter || a.type == TextAnimation::Type::Scramble ||
                       a.type == TextAnimation::Type::Glitch;
    double p = a.type == TextAnimation::Type::Typewriter ? (raw > 0.0 ? 1.0 : 0.0) : steps ? raw : a.easing.apply(raw);
    if (!isIn)
        p = 1.0 - p;
    s.step = int(std::floor(localSec * 20.0));

    switch (a.type) {
    case TextAnimation::Type::None: break;
    case TextAnimation::Type::Fade: s.opacity = std::clamp(p, 0.0, 1.0); break;
    case TextAnimation::Type::SlideUp:
        s.dy = (1.0 - p) * 0.5 * fontSize;
        s.opacity = std::clamp(p, 0.0, 1.0);
        break;
    case TextAnimation::Type::SlideDown:
        s.dy = -(1.0 - p) * 0.5 * fontSize;
        s.opacity = std::clamp(p, 0.0, 1.0);
        break;
    case TextAnimation::Type::Pop:
        s.scale = std::max(0.0, p);
        s.opacity = std::clamp(p * 3.0, 0.0, 1.0);
        break;
    case TextAnimation::Type::Typewriter: s.opacity = p; break;
    case TextAnimation::Type::Tracking: {
        const double fromCentre = unitCount > 1 ? (unitIndex - (unitCount - 1) / 2.0) : 0.0;
        s.dx = (1.0 - p) * 0.6 * fontSize * fromCentre;
        s.opacity = std::clamp(p, 0.0, 1.0);
        break;
    }
    case TextAnimation::Type::Scramble:
        // Random characters while "decoding", then the real one.
        s.opacity = p > 0.0 ? 1.0 : 0.0;
        s.scramble = p > 0.0 && p < 1.0;
        break;
    case TextAnimation::Type::Glitch: {
        s.opacity = p > 0.0 ? 1.0 : 0.0;
        if (p > 0.0 && p < 1.0) {
            const double k = 1.0 - p;
            quint32 h = quint32(unitIndex) * 2246822519u ^ quint32(s.step) * 3266489917u;
            h ^= h >> 15;
            const double r1 = double(h & 0xFFFF) / 65535.0, r2 = double((h >> 16) & 0xFFFF) / 65535.0;
            s.dx = (r1 - 0.5) * 0.5 * fontSize * k;
            s.opacity = r2 < 0.25 * k ? 0.0 : 1.0; // flicker
            s.glitch = k;
        }
        break;
    }
    }
    return s;
}

QTransform textPathTransform(const TextStyle& style, QPointF c, double offset)
{
    QTransform m;
    if (style.pathType == 1) { // arc around a circle centred (0, R)
        const double R = style.pathRadius;
        const double theta = (c.x() + offset) / R;
        const double r = R - c.y();
        m.translate(r * std::sin(theta), R - r * std::cos(theta));
        m.rotateRadians(theta);
        m.translate(-c.x(), -c.y());
    } else if (style.pathType == 2) { // sine wave
        const double k = 2.0 * std::numbers::pi / style.waveLength;
        const double ph = (c.x() + offset) * k;
        m.translate(c.x(), c.y() + style.waveAmplitude * std::sin(ph));
        m.rotateRadians(std::atan(style.waveAmplitude * k * std::cos(ph)));
        m.translate(-c.x(), -c.y());
    }
    return m;
}

QRectF textBounds(const TextStyle& style, double tracking, double pathOffset)
{
    const auto layout = layoutText(style, tracking);
    if (style.pathType == 0)
        return layout->bounds;
    QRectF r;
    for (const TextElement& e : layout->chars)
        r |= textPathTransform(style, e.bounds.center(), pathOffset).mapRect(e.bounds);
    return r.isEmpty() ? layout->bounds : r;
}

void drawText(QPainter& p, const TextStyle& style, double tracking, double localSec, double clipSec, double pathOffset)
{
    const auto layout = layoutText(style, tracking);
    auto unitOf = [](TextAnimation::Unit u) { return int(u); };
    const bool inOn = style.in.type != TextAnimation::Type::None;
    const bool outOn = style.out.type != TextAnimation::Type::None;
    auto perChar = [](TextAnimation::Type t) {
        return t == TextAnimation::Type::Tracking || t == TextAnimation::Type::Scramble || t == TextAnimation::Type::Glitch;
    };
    // Draw at the finest granularity any active animator (or the path) needs.
    int gran = 2; // 0 char, 1 word, 2 line
    if (inOn) gran = std::min(gran, unitOf(style.in.unit));
    if (outOn) gran = std::min(gran, unitOf(style.out.unit));
    if (perChar(style.in.type) || perChar(style.out.type) || style.pathType != 0)
        gran = 0;
    const QVector<TextElement>& elems = gran == 0 ? layout->chars : gran == 1 ? layout->words : layout->lines;

    auto unitIndex = [&](const TextElement& e, TextAnimation::Unit u) {
        return u == TextAnimation::Unit::Character ? e.charIndex : u == TextAnimation::Unit::Word ? e.wordIndex : e.lineIndex;
    };
    auto unitCount = [&](TextAnimation::Unit u) {
        return u == TextAnimation::Unit::Character ? layout->charCount
               : u == TextAnimation::Unit::Word    ? layout->wordCount
                                                   : layout->lineCount;
    };

    // Fill: solid, or a linear gradient across the whole text block.
    QBrush fill(QColor::fromRgba(style.fill));
    if (style.fill2 >> 24) {
        const QRectF b = textBounds(style, tracking, pathOffset);
        const double a = style.gradientAngle * std::numbers::pi / 180.0;
        const QPointF d(std::cos(a), std::sin(a));
        const double half = (std::abs(d.x()) * b.width() + std::abs(d.y()) * b.height()) / 2.0;
        QLinearGradient g(b.center() - d * half, b.center() + d * half);
        g.setColorAt(0, QColor::fromRgba(style.fill));
        g.setColorAt(1, QColor::fromRgba(style.fill2));
        fill = QBrush(g);
    }
    const QColor stroke = QColor::fromRgba(style.stroke);
    const bool hasStroke = style.strokeWidth > 0.0 && stroke.alpha() > 0;
    QPen pen(stroke, style.strokeWidth * 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); // half hidden under fill
    const double baseOpacity = p.opacity();
    static const QString scrambleChars = QStringLiteral("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789#%&@$*+=<>/?");
    std::optional<QFont> font;

    for (const TextElement& e : elems) {
        UnitState st;
        for (int k = 0; k < 2; ++k) {
            const bool isIn = k == 0;
            const TextAnimation& anim = isIn ? style.in : style.out;
            if (anim.type == TextAnimation::Type::None)
                continue;
            const UnitState a = evaluateTextAnimation(anim, isIn, unitIndex(e, anim.unit), unitCount(anim.unit), localSec,
                                                      clipSec, style.size);
            st.opacity *= a.opacity;
            st.dx += a.dx;
            st.dy += a.dy;
            st.scale *= a.scale;
            st.scramble = st.scramble || a.scramble;
            st.glitch = std::max(st.glitch, a.glitch);
            st.step = a.step;
        }
        if (st.opacity <= 0.0 || st.scale <= 0.0)
            continue;
        QPainterPath path = e.path;
        if (st.scramble) {
            if (!font)
                font = makeFont(style);
            const quint32 h = quint32(e.charIndex) * 2654435761u ^ quint32(st.step) * 97u;
            QPainterPath glyph;
            glyph.addText(0, 0, *font, scrambleChars.mid(int(h % quint32(scrambleChars.size())), 1));
            path = QTransform::fromTranslate(e.bounds.center().x() - glyph.boundingRect().center().x(),
                                             e.bounds.center().y() - glyph.boundingRect().center().y())
                       .map(glyph);
        }
        p.save();
        p.setOpacity(baseOpacity * st.opacity);
        if (style.pathType != 0)
            p.setTransform(textPathTransform(style, e.bounds.center(), pathOffset), true);
        const QPointF c = e.bounds.center();
        p.translate(c.x() + st.dx, c.y() + st.dy);
        p.scale(st.scale, st.scale);
        p.translate(-c.x(), -c.y());
        if (st.glitch > 0.0) { // RGB split copies behind the text
            const double off = st.glitch * 0.08 * style.size;
            p.fillPath(QTransform::fromTranslate(-off, 0).map(path), QColor(255, 0, 80, 170));
            p.fillPath(QTransform::fromTranslate(off, 0).map(path), QColor(0, 230, 255, 170));
        }
        if (hasStroke)
            p.strokePath(path, pen);
        p.fillPath(path, fill);
        p.restore();
    }
}

// ============================================================== particles
void drawParticles(QPainter& p, const ParticleStyle& s, double seconds)
{
    const QVector<Particle> parts = simulateParticles(s, seconds);
    if (parts.isEmpty())
        return;
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    if (s.additive)
        p.setCompositionMode(QPainter::CompositionMode_Plus);
    const double baseOpacity = p.opacity();
    // Soft glow sprites (one per colour), drawn scaled: much faster than a
    // radial gradient per particle.
    static thread_local QHash<quint32, QImage> sprites;
    auto sprite = [&](quint32 argb) -> const QImage& {
        auto it = sprites.find(argb);
        if (it == sprites.end()) {
            QImage img(64, 64, QImage::Format_ARGB32_Premultiplied);
            img.fill(Qt::transparent);
            QPainter g(&img);
            g.setRenderHint(QPainter::Antialiasing);
            QRadialGradient rg(32, 32, 32);
            const QColor c = QColor::fromRgba(argb);
            QColor mid = c, edge = c;
            mid.setAlphaF(c.alphaF() * 0.35);
            edge.setAlpha(0);
            rg.setColorAt(0, c);
            rg.setColorAt(0.35, mid);
            rg.setColorAt(1, edge);
            g.fillRect(img.rect(), rg);
            g.end();
            if (sprites.size() > 64)
                sprites.clear();
            it = sprites.insert(argb, img);
        }
        return it.value();
    };
    static const QPainterPath star = [] {
        QPainterPath path;
        for (int i = 0; i < 10; ++i) {
            const double r = i % 2 ? 0.2 : 0.5, a = -std::numbers::pi / 2 + i * std::numbers::pi / 5;
            const QPointF pt(r * std::cos(a), r * std::sin(a));
            if (i == 0) path.moveTo(pt); else path.lineTo(pt);
        }
        path.closeSubpath();
        return path;
    }();
    for (const Particle& q : parts) {
        const QColor col = QColor::fromRgba(q.color);
        p.setOpacity(baseOpacity * q.opacity);
        p.save();
        p.translate(q.pos);
        const double sz = q.size;
        switch (s.shape) {
        case ParticleStyle::Shape::Circle:
            p.setPen(Qt::NoPen);
            p.setBrush(col);
            p.drawEllipse(QPointF(0, 0), sz / 2, sz / 2);
            break;
        case ParticleStyle::Shape::Square:
            p.rotate(q.angle);
            p.fillRect(QRectF(-sz / 2, -sz / 2, sz, sz), col);
            break;
        case ParticleStyle::Shape::Confetti: {
            p.rotate(q.angle);
            // Paper flutter: the piece turns, so its height shrinks and grows.
            const double flip = std::abs(std::cos(q.angle * std::numbers::pi / 90.0)) * 0.8 + 0.2;
            p.fillRect(QRectF(-sz / 2, -sz * 0.3 * flip, sz, sz * 0.6 * flip), col);
            break;
        }
        case ParticleStyle::Shape::Star:
            p.rotate(q.angle);
            p.scale(sz, sz);
            p.fillPath(star, col);
            break;
        case ParticleStyle::Shape::Streak: {
            const double v = std::hypot(q.velocity.x(), q.velocity.y());
            const double len = std::clamp(v * 0.035, sz * 2, sz * 30);
            p.rotate(std::atan2(q.velocity.y(), q.velocity.x()) * 180.0 / std::numbers::pi);
            QLinearGradient g(-len, 0, 0, 0);
            QColor tail = col;
            tail.setAlpha(0);
            g.setColorAt(0, tail);
            g.setColorAt(1, col);
            p.setPen(QPen(QBrush(g), std::max(1.0, sz), Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(-len, 0), QPointF(0, 0));
            break;
        }
        case ParticleStyle::Shape::Glow:
            p.drawImage(QRectF(-sz, -sz, 2 * sz, 2 * sz), sprite(q.color));
            break;
        case ParticleStyle::Shape::Ring:
            p.setPen(QPen(col, std::max(1.0, sz * 0.1)));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QPointF(0, 0), sz / 2, sz / 2);
            break;
        }
        p.restore();
    }
    p.restore();
}

// ================================================================= shapes
QPainterPath shapePath(const ShapeStyle& s)
{
    QPainterPath path;
    const QRectF r(-s.width / 2, -s.height / 2, s.width, s.height);
    switch (s.type) {
    case ShapeStyle::Type::Rectangle:
        if (s.corner > 0)
            path.addRoundedRect(r, std::min(s.corner, s.width / 2), std::min(s.corner, s.height / 2));
        else
            path.addRect(r);
        break;
    case ShapeStyle::Type::Ellipse: path.addEllipse(r); break;
    case ShapeStyle::Type::Polygon:
    case ShapeStyle::Type::Star: {
        const bool star = s.type == ShapeStyle::Type::Star;
        const int n = star ? s.points * 2 : s.points;
        QPolygonF poly;
        for (int i = 0; i < n; ++i) {
            const double a = -std::numbers::pi / 2 + 2 * std::numbers::pi * i / n; // first point straight up
            const double k = star && (i % 2) ? s.innerRatio : 1.0;
            poly << QPointF(std::cos(a) * s.width / 2 * k, std::sin(a) * s.height / 2 * k);
        }
        poly << poly.first();
        path.addPolygon(poly);
        path.closeSubpath();
        break;
    }
    }
    return path;
}

QPainterPath trimPath(const QPainterPath& path, double startPercent, double endPercent)
{
    double a = std::clamp(std::min(startPercent, endPercent), 0.0, 100.0) / 100.0;
    double b = std::clamp(std::max(startPercent, endPercent), 0.0, 100.0) / 100.0;
    if (a <= 0.0 && b >= 1.0)
        return path;
    QPainterPath out;
    if (b <= a)
        return out;
    // Flatten to polylines and keep the [a, b] fraction of the total length.
    const QList<QPolygonF> polys = path.toSubpathPolygons();
    double total = 0;
    for (const QPolygonF& poly : polys)
        for (int i = 1; i < poly.size(); ++i)
            total += QLineF(poly[i - 1], poly[i]).length();
    const double from = a * total, to = b * total;
    double pos = 0;
    for (const QPolygonF& poly : polys) {
        bool drawing = false;
        for (int i = 1; i < poly.size(); ++i) {
            const QLineF seg(poly[i - 1], poly[i]);
            const double len = seg.length();
            const double s0 = pos, s1 = pos + len;
            pos = s1;
            if (s1 <= from || s0 >= to || len <= 0) {
                drawing = false;
                continue;
            }
            const QPointF p0 = seg.pointAt(std::max(0.0, (from - s0) / len));
            const QPointF p1 = seg.pointAt(std::min(1.0, (to - s0) / len));
            if (!drawing) {
                out.moveTo(p0);
                drawing = true;
            }
            out.lineTo(p1);
        }
    }
    return out;
}

void drawShape(QPainter& p, const ShapeStyle& s, double trimStart, double trimEnd)
{
    const QPainterPath full = shapePath(s);
    const QPainterPath path = trimPath(full, trimStart, trimEnd);
    const QColor fill = QColor::fromRgba(s.fill);
    const QColor stroke = QColor::fromRgba(s.stroke);
    if (fill.alpha() > 0)
        p.fillPath(path, fill);
    if (s.strokeWidth > 0 && stroke.alpha() > 0)
        p.strokePath(path, QPen(stroke, s.strokeWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
}

} // namespace mf
