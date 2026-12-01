#include "Layers.h"

#include <QFontMetricsF>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <QTextBoundaryFinder>
#include <QTextLayout>

#include <QJsonDocument>

#include <cmath>
#include <numbers>

namespace mf {

// ================================================================ geometry
QTransform localTransform(const Clip& c, Flicks t)
{
    QTransform m;
    m.translate(c.value(prop::PosX, t), c.value(prop::PosY, t));
    m.rotate(c.value(prop::Rotation, t));
    m.scale(c.value(prop::ScaleX, t) / 100.0, c.value(prop::ScaleY, t) / 100.0);
    m.translate(-c.value(prop::AnchorX, t), -c.value(prop::AnchorY, t));
    return m;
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
        size = layoutText(style, c.value(prop::Tracking, t))->bounds.size();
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
    for (const Track& tr : ctx.timeline.tracks) {
        if (tr.type != TrackType::Video || tr.hidden)
            continue;
        const Clip* c = clipAt(tr, t);
        if (!c || !c->enabled)
            continue;
        LayerState s;
        if (evaluateClip(ctx, tr.id, *c, t, idx, &s))
            out.push_back(s);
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
    double p = a.type == TextAnimation::Type::Typewriter ? (raw > 0.0 ? 1.0 : 0.0) : a.easing.apply(raw);
    if (!isIn)
        p = 1.0 - p;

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
    }
    return s;
}

void drawText(QPainter& p, const TextStyle& style, double tracking, double localSec, double clipSec)
{
    const auto layout = layoutText(style, tracking);
    auto unitOf = [](TextAnimation::Unit u) { return int(u); };
    const bool inOn = style.in.type != TextAnimation::Type::None;
    const bool outOn = style.out.type != TextAnimation::Type::None;
    // Draw at the finest granularity any active animator needs.
    int gran = 2; // 0 char, 1 word, 2 line
    if (inOn) gran = std::min(gran, unitOf(style.in.unit));
    if (outOn) gran = std::min(gran, unitOf(style.out.unit));
    if (style.in.type == TextAnimation::Type::Tracking || style.out.type == TextAnimation::Type::Tracking)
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

    const QColor fill = QColor::fromRgba(style.fill);
    const QColor stroke = QColor::fromRgba(style.stroke);
    const bool hasStroke = style.strokeWidth > 0.0 && stroke.alpha() > 0;
    QPen pen(stroke, style.strokeWidth * 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin); // half hidden under fill
    const double baseOpacity = p.opacity();

    for (const TextElement& e : elems) {
        UnitState st;
        if (inOn) {
            const UnitState a = evaluateTextAnimation(style.in, true, unitIndex(e, style.in.unit),
                                                      unitCount(style.in.unit), localSec, clipSec, style.size);
            st.opacity *= a.opacity;
            st.dx += a.dx;
            st.dy += a.dy;
            st.scale *= a.scale;
        }
        if (outOn) {
            const UnitState a = evaluateTextAnimation(style.out, false, unitIndex(e, style.out.unit),
                                                      unitCount(style.out.unit), localSec, clipSec, style.size);
            st.opacity *= a.opacity;
            st.dx += a.dx;
            st.dy += a.dy;
            st.scale *= a.scale;
        }
        if (st.opacity <= 0.0 || st.scale <= 0.0)
            continue;
        p.save();
        p.setOpacity(baseOpacity * st.opacity);
        const QPointF c = e.bounds.center();
        p.translate(c.x() + st.dx, c.y() + st.dy);
        p.scale(st.scale, st.scale);
        p.translate(-c.x(), -c.y());
        if (hasStroke)
            p.strokePath(e.path, pen);
        p.fillPath(e.path, fill);
        p.restore();
    }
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
