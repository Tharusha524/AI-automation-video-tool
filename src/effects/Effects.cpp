#include "Effects.h"

#include "ImageOps.h"

#include <QColor>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QPainter>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mf {

using namespace img;

namespace {
constexpr double kPi = std::numbers::pi;

QColor settingColour(const QJsonObject& s, const QString& key, const QString& def)
{
    const QString v = s.value(key).toString(def);
    QColor c(v.size() == 9 ? QStringLiteral("#") + v.mid(3) : v);
    if (v.size() == 9)
        c.setAlpha(v.mid(1, 2).toInt(nullptr, 16));
    return c.isValid() ? c : QColor(def);
}

// Unpremultiply / premultiply helpers on one pixel.
inline void unpremul(quint32 p, int& a, int& r, int& g, int& b)
{
    a = int(p >> 24);
    r = int((p >> 16) & 255);
    g = int((p >> 8) & 255);
    b = int(p & 255);
    if (a > 0 && a < 255) {
        r = std::min(255, r * 255 / a);
        g = std::min(255, g * 255 / a);
        b = std::min(255, b * 255 / a);
    }
}
inline quint32 premul(int a, int r, int g, int b)
{
    if (a < 255) {
        r = r * a / 255;
        g = g * a / 255;
        b = b * a / 255;
    }
    return pack(a, clamp255(r), clamp255(g), clamp255(b));
}

quint32 hash32(quint32 x)
{
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return x;
}

// ----------------------------------------------------------- effects
void fxBlur(QImage& im, const ParamFn& p, const EffectContext& c)
{
    blur(im, p("radius") * c.scale);
}

void fxLensBlur(QImage& im, const ParamFn& p, const EffectContext& c)
{
    lensBlur(im, p("radius") * c.scale, p("highlights"));
}

void fxDirectionalBlur(QImage& im, const ParamFn& p, const EffectContext& c)
{
    directionalBlur(im, p("angle"), p("length") * c.scale);
}

void fxGlow(QImage& im, const ParamFn& p, const EffectContext& c)
{
    const double th = p("threshold") / 100.0;
    const double intensity = p("intensity") / 100.0;
    // Bright parts only
    QImage bright(im.size(), QImage::Format_ARGB32_Premultiplied);
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const auto* s = reinterpret_cast<const quint32*>(im.constScanLine(y));
            auto* d = reinterpret_cast<quint32*>(bright.scanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                const quint32 px = s[x];
                const int r = int((px >> 16) & 255), g = int((px >> 8) & 255), b = int(px & 255);
                const double lum = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255.0;
                const double k = th >= 1.0 ? 0.0 : std::clamp((lum - th) / (1.0 - th), 0.0, 1.0);
                d[x] = pack(int(int(px >> 24) * k), int(r * k), int(g * k), int(b * k));
            }
        }
    });
    blur(bright, p("radius") * c.scale);
    // Screen-like add
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            const auto* g = reinterpret_cast<const quint32*>(bright.constScanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                const quint32 a = d[x], b = g[x];
                auto ch = [&](int shift) {
                    const int va = int((a >> shift) & 255);
                    const int vb = int(((b >> shift) & 255) * intensity);
                    return clamp255(va + vb - va * vb / 255);
                };
                d[x] = pack(ch(24), ch(16), ch(8), ch(0));
            }
        }
    });
}

void fxVignette(QImage& im, const ParamFn& p, const EffectContext&)
{
    const double amount = p("amount") / 100.0;
    const double size = std::max(0.05, p("size") / 100.0);
    const double soft = std::max(0.01, p("softness") / 100.0);
    const double cx = im.width() / 2.0, cy = im.height() / 2.0;
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                const double nx = (x - cx) / cx, ny = (y - cy) / cy;
                const double r = std::sqrt(nx * nx + ny * ny) / std::sqrt(2.0);
                const double t = std::clamp((r - size * (1 - soft)) / (soft * 1.0 + 1e-6), 0.0, 1.0);
                const double f = 1.0 - amount * t * t * (3 - 2 * t); // smoothstep
                const quint32 px = d[x];
                d[x] = pack(int(px >> 24), int(((px >> 16) & 255) * f), int(((px >> 8) & 255) * f), int((px & 255) * f));
            }
        }
    });
}

void fxGrain(QImage& im, const ParamFn& p, const EffectContext& c, bool colour)
{
    const double amount = p("amount") / 100.0 * 255.0;
    const int cell = std::max(1, int(std::lround(p("size") * c.scale)));
    const quint32 seed = quint32(c.frame) * 0x9E3779B9u;
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                const quint32 h = hash32(quint32(x / cell) * 73856093u ^ quint32(y / cell) * 19349663u ^ seed);
                const quint32 px = d[x];
                const int a = int(px >> 24);
                auto n = [&](int k) { return (double((h >> (k * 8)) & 255) / 255.0 - 0.5) * amount * a / 255.0; };
                const double nm = n(0);
                d[x] = pack(a, std::clamp(int(((px >> 16) & 255) + (colour ? n(1) : nm)), 0, a),
                            std::clamp(int(((px >> 8) & 255) + (colour ? n(2) : nm)), 0, a),
                            std::clamp(int((px & 255) + (colour ? n(3) : nm)), 0, a));
            }
        }
    });
}

void fxSharpen(QImage& im, const ParamFn& p, const EffectContext& c)
{
    const double amount = p("amount") / 100.0;
    QImage soft = im;
    blur(soft, std::max(1.0, 1.5 * c.scale));
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            const auto* s = reinterpret_cast<const quint32*>(soft.constScanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                const quint32 a = d[x], b = s[x];
                const int al = int(a >> 24);
                auto ch = [&](int shift) {
                    const int va = int((a >> shift) & 255), vb = int((b >> shift) & 255);
                    return std::clamp(int(va + amount * (va - vb)), 0, al);
                };
                d[x] = pack(al, ch(16), ch(8), ch(0));
            }
        }
    });
}

void fxRgbSplit(QImage& im, const ParamFn& p, const EffectContext& c)
{
    const double amt = p("amount") * c.scale;
    if (amt < 0.25)
        return;
    const double a = p("angle") * kPi / 180.0;
    const double dx = std::cos(a) * amt, dy = std::sin(a) * amt;
    const QImage src = im;
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                const quint32 r = sample(src, x + dx, y + dy);
                const quint32 g = reinterpret_cast<const quint32*>(src.constScanLine(y))[x];
                const quint32 b = sample(src, x - dx, y - dy);
                const int al = std::max({int(r >> 24), int(g >> 24), int(b >> 24)});
                d[x] = pack(al, int((r >> 16) & 255), int((g >> 8) & 255), int(b & 255));
            }
        }
    });
}

void fxColour(QImage& im, const ParamFn& p, const EffectContext&)
{
    const double exposure = std::pow(2.0, p("exposure"));
    const double contrast = 1.0 + p("contrast") / 100.0;
    const double brightness = p("brightness") / 100.0;
    const double gamma = std::max(0.05, p("gamma"));
    const double sat = p("saturation") / 100.0;
    const double temp = p("temperature") / 100.0;
    const double tint = p("tint") / 100.0;
    const double hue = p("hue") * kPi / 180.0;
    // Per-channel tone curve (exposure, brightness, contrast, gamma)
    int lut[256];
    for (int i = 0; i < 256; ++i) {
        double v = i / 255.0 * exposure + brightness;
        v = (v - 0.5) * contrast + 0.5;
        v = std::pow(std::clamp(v, 0.0, 1.0), 1.0 / gamma);
        lut[i] = clamp255(int(std::lround(v * 255)));
    }
    // White balance gains
    const double gr = 1.0 + 0.25 * temp + 0.05 * tint, gg = 1.0 - 0.15 * tint, gb = 1.0 - 0.25 * temp + 0.05 * tint;
    // Hue rotation matrix (YIQ-style rotation in RGB)
    const double cosH = std::cos(hue), sinH = std::sin(hue);
    const double m[9] = {0.299 + 0.701 * cosH + 0.168 * sinH, 0.587 - 0.587 * cosH + 0.330 * sinH,
                         0.114 - 0.114 * cosH - 0.497 * sinH, 0.299 - 0.299 * cosH - 0.328 * sinH,
                         0.587 + 0.413 * cosH + 0.035 * sinH, 0.114 - 0.114 * cosH + 0.292 * sinH,
                         0.299 - 0.300 * cosH + 1.250 * sinH, 0.587 - 0.588 * cosH - 1.050 * sinH,
                         0.114 + 0.886 * cosH - 0.203 * sinH};
    const bool doHue = std::abs(hue) > 1e-6;
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                int a, r, g, b;
                unpremul(d[x], a, r, g, b);
                if (a == 0)
                    continue;
                double fr = lut[r] * gr, fg = lut[g] * gg, fb = lut[b] * gb;
                if (doHue) {
                    const double nr = m[0] * fr + m[1] * fg + m[2] * fb;
                    const double ng = m[3] * fr + m[4] * fg + m[5] * fb;
                    const double nb = m[6] * fr + m[7] * fg + m[8] * fb;
                    fr = nr;
                    fg = ng;
                    fb = nb;
                }
                const double l = 0.2126 * fr + 0.7152 * fg + 0.0722 * fb;
                fr = l + (fr - l) * sat;
                fg = l + (fg - l) * sat;
                fb = l + (fb - l) * sat;
                d[x] = premul(a, int(fr + 0.5), int(fg + 0.5), int(fb + 0.5));
            }
        }
    });
}

void fxLut(QImage& im, const ParamFn& p, const QJsonObject& s)
{
    int n = 0;
    QVector<float> lut;
    if (!loadCubeLut(s.value(QStringLiteral("file")).toString(), &n, &lut))
        return; // no / invalid file: effect does nothing (inspector shows the error)
    const double mix = std::clamp(p("intensity") / 100.0, 0.0, 1.0);
    auto at = [&](int r, int g, int b, int ch) { return lut[((b * n + g) * n + r) * 3 + ch]; };
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                int a, r, g, b;
                unpremul(d[x], a, r, g, b);
                if (a == 0)
                    continue;
                const double fr = r / 255.0 * (n - 1), fg = g / 255.0 * (n - 1), fb = b / 255.0 * (n - 1);
                const int r0 = std::min(int(fr), n - 2), g0 = std::min(int(fg), n - 2), b0 = std::min(int(fb), n - 2);
                const double tr = fr - r0, tg = fg - g0, tb = fb - b0;
                double out[3];
                for (int ch = 0; ch < 3; ++ch) {
                    // Trilinear interpolation
                    const double c00 = at(r0, g0, b0, ch) * (1 - tr) + at(r0 + 1, g0, b0, ch) * tr;
                    const double c10 = at(r0, g0 + 1, b0, ch) * (1 - tr) + at(r0 + 1, g0 + 1, b0, ch) * tr;
                    const double c01 = at(r0, g0, b0 + 1, ch) * (1 - tr) + at(r0 + 1, g0, b0 + 1, ch) * tr;
                    const double c11 = at(r0, g0 + 1, b0 + 1, ch) * (1 - tr) + at(r0 + 1, g0 + 1, b0 + 1, ch) * tr;
                    out[ch] = ((c00 * (1 - tg) + c10 * tg) * (1 - tb) + (c01 * (1 - tg) + c11 * tg) * tb) * 255.0;
                }
                d[x] = premul(a, int(r + (out[0] - r) * mix + 0.5), int(g + (out[1] - g) * mix + 0.5),
                              int(b + (out[2] - b) * mix + 0.5));
            }
        }
    });
}

void fxWave(QImage& im, const ParamFn& p, const EffectContext& c)
{
    const double amp = p("amplitude") * c.scale;
    const double wl = std::max(1.0, p("wavelength") * c.scale);
    const double a = p("angle") * kPi / 180.0;
    const double phase = 2 * kPi * p("speed") * c.timeSec;
    const double dx = std::cos(a), dy = std::sin(a); // displacement direction
    const QImage src = im;
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                const double along = -dy * x + dx * y; // coordinate across the displacement
                const double off = amp * std::sin(2 * kPi * along / wl + phase);
                d[x] = sample(src, x + dx * off, y + dy * off);
            }
        }
    });
}

void fxLightRays(QImage& im, const ParamFn& p, const EffectContext& c)
{
    const double th = p("threshold") / 100.0;
    const double length = std::clamp(p("length") / 100.0, 0.0, 0.95);
    const double intensity = p("intensity") / 100.0;
    // Work at quarter resolution: rays are soft by nature.
    const int f = 4;
    QImage small = ensurePremultiplied(im.scaled(std::max(1, im.width() / f), std::max(1, im.height() / f),
                                                 Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    // Keep bright parts
    for (int y = 0; y < small.height(); ++y) {
        auto* d = reinterpret_cast<quint32*>(small.scanLine(y));
        for (int x = 0; x < small.width(); ++x) {
            const quint32 px = d[x];
            const double lum = (0.2126 * ((px >> 16) & 255) + 0.7152 * ((px >> 8) & 255) + 0.0722 * (px & 255)) / 255.0;
            const double k = th >= 1 ? 0 : std::clamp((lum - th) / (1 - th), 0.0, 1.0);
            d[x] = pack(int((px >> 24) * k), int(((px >> 16) & 255) * k), int(((px >> 8) & 255) * k), int((px & 255) * k));
        }
    }
    const double cx = small.width() / 2.0 + p("centerX") * c.scale / f;
    const double cy = small.height() / 2.0 + p("centerY") * c.scale / f;
    QImage rays(small.size(), QImage::Format_ARGB32_Premultiplied);
    const int n = 32;
    parallelRows(small.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(rays.scanLine(y));
            for (int x = 0; x < small.width(); ++x) {
                double acc[4] = {0, 0, 0, 0}, wsum = 0;
                for (int i = 0; i < n; ++i) {
                    const double t = length * i / n; // march towards the centre
                    const double w = 1.0 - double(i) / n;
                    const quint32 s = sample(small, x + (cx - x) * t, y + (cy - y) * t);
                    acc[0] += w * (s >> 24);
                    acc[1] += w * ((s >> 16) & 255);
                    acc[2] += w * ((s >> 8) & 255);
                    acc[3] += w * (s & 255);
                    wsum += w;
                }
                d[x] = pack(int(acc[0] / wsum), int(acc[1] / wsum), int(acc[2] / wsum), int(acc[3] / wsum));
            }
        }
    });
    const QImage up = ensurePremultiplied(rays.scaled(im.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    im.bits(); // un-share before parallel writes
    parallelRows(im.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* d = reinterpret_cast<quint32*>(im.scanLine(y));
            const auto* r = reinterpret_cast<const quint32*>(up.constScanLine(y));
            for (int x = 0; x < im.width(); ++x) {
                const quint32 a = d[x], b = r[x];
                auto ch = [&](int s) { return clamp255(int((a >> s) & 255) + int(((b >> s) & 255) * intensity)); };
                d[x] = pack(ch(24), ch(16), ch(8), ch(0));
            }
        }
    });
}

void fxDropShadow(QImage& im, const ParamFn& p, const QJsonObject& s, const EffectContext& c)
{
    const double dist = p("distance") * c.scale;
    const double ang = p("angle") * kPi / 180.0;
    const double opacity = p("opacity") / 100.0;
    const QColor col = settingColour(s, QStringLiteral("color"), QStringLiteral("#ff000000"));
    QImage shadow(im.size(), QImage::Format_ARGB32_Premultiplied);
    shadow.fill(Qt::transparent);
    {
        // Silhouette of the layer, in the shadow colour, offset.
        QPainter sp(&shadow);
        sp.drawImage(QPointF(std::cos(ang) * dist, std::sin(ang) * dist), im);
        sp.setCompositionMode(QPainter::CompositionMode_SourceIn);
        QColor c2 = col;
        c2.setAlphaF(std::clamp(c2.alphaF() * opacity, 0.0, 1.0));
        sp.fillRect(shadow.rect(), c2);
    }
    blur(shadow, p("softness") * c.scale);
    QPainter pnt(&shadow);
    pnt.drawImage(0, 0, im); // layer on top of its shadow
    pnt.end();
    im = shadow;
}

void fxGradient(QImage& im, const ParamFn& p, const QJsonObject& s)
{
    const double a = p("angle") * kPi / 180.0;
    const QColor c1 = settingColour(s, QStringLiteral("color1"), QStringLiteral("#ffff6a00"));
    const QColor c2 = settingColour(s, QStringLiteral("color2"), QStringLiteral("#ffee0979"));
    const QPointF centre(im.width() / 2.0, im.height() / 2.0);
    const double half = 0.5 * (std::abs(std::cos(a)) * im.width() + std::abs(std::sin(a)) * im.height());
    const QPointF d(std::cos(a) * half, std::sin(a) * half);
    QLinearGradient g(centre - d, centre + d);
    g.setColorAt(0, c1);
    g.setColorAt(1, c2);
    const int mode = s.value(QStringLiteral("mode")).toString(QStringLiteral("0")).toInt();
    const QPainter::CompositionMode modes[] = {QPainter::CompositionMode_SourceAtop, QPainter::CompositionMode_Overlay,
                                               QPainter::CompositionMode_Multiply, QPainter::CompositionMode_Screen};
    QImage overlay(im.size(), QImage::Format_ARGB32_Premultiplied);
    overlay.fill(Qt::transparent);
    {
        QPainter op(&overlay);
        op.fillRect(overlay.rect(), g);
        op.setCompositionMode(QPainter::CompositionMode_DestinationIn); // only where the layer is
        op.drawImage(0, 0, im);
    }
    QPainter pnt(&im);
    pnt.setOpacity(std::clamp(p("opacity") / 100.0, 0.0, 1.0));
    pnt.setCompositionMode(modes[std::clamp(mode, 0, 3)]);
    pnt.drawImage(0, 0, overlay);
}

} // namespace

// ============================================================== registry
QString effectPropertyName(const QString& uid, const QString& key)
{
    return QStringLiteral("fx.%1.%2").arg(uid, key);
}

const QVector<EffectDef>& effectRegistry()
{
    using K = SettingDef::Kind;
    static const QVector<EffectDef> defs = {
        {"blur", "Gaussian Blur", "Blur & Sharpen", "Soft, even blur.",
         {{"radius", "Radius", 0, 500, 10, 0.5, " px", true}}, {}, false},
        {"lensblur", "Lens Blur", "Blur & Sharpen", "Camera-like blur: round, with bright spots as soft discs.",
         {{"radius", "Radius", 0, 300, 20, 0.5, " px", true}, {"highlights", "Highlights", 0, 100, 50, 1, " %"}}, {}, false},
        {"dirblur", "Directional Blur", "Blur & Sharpen", "Motion-style blur along one direction.",
         {{"angle", "Angle", -360, 360, 0, 1, "°"}, {"length", "Length", 0, 200, 30, 1, " px", true}}, {}, true},
        {"sharpen", "Sharpen", "Blur & Sharpen", "Crisper edges (unsharp mask).",
         {{"amount", "Amount", 0, 300, 60, 1, " %"}}, {}, false},
        {"glow", "Glow", "Light", "Bright areas glow softly.",
         {{"threshold", "Threshold", 0, 100, 60, 1, " %"},
          {"radius", "Radius", 0, 300, 25, 0.5, " px", true},
          {"intensity", "Intensity", 0, 400, 100, 1, " %"}}, {}, false},
        {"bloom", "Bloom", "Light", "Wide, dreamy highlight bloom.",
         {{"threshold", "Threshold", 0, 100, 75, 1, " %"},
          {"radius", "Radius", 0, 500, 80, 0.5, " px", true},
          {"intensity", "Intensity", 0, 400, 70, 1, " %"}}, {}, false},
        {"rays", "Light Rays", "Light", "Light streaks from bright areas towards a point.",
         {{"threshold", "Threshold", 0, 100, 55, 1, " %"},
          {"length", "Length", 0, 95, 50, 1, " %"},
          {"intensity", "Intensity", 0, 400, 120, 1, " %"},
          {"centerX", "Centre X", -5000, 5000, 0, 1, " px", true},
          {"centerY", "Centre Y", -5000, 5000, 0, 1, " px", true}}, {}, true},
        {"vignette", "Vignette", "Stylize", "Darkens the edges.",
         {{"amount", "Amount", 0, 100, 50, 1, " %"}, {"size", "Size", 5, 100, 60, 1, " %"},
          {"softness", "Softness", 1, 100, 60, 1, " %"}}, {}, false},
        {"grain", "Film Grain", "Stylize", "Animated monochrome film grain.",
         {{"amount", "Amount", 0, 100, 12, 0.5, " %"}, {"size", "Size", 1, 8, 1.5, 0.5, " px", true}}, {}, false},
        {"noise", "Noise", "Stylize", "Animated colour noise.",
         {{"amount", "Amount", 0, 100, 15, 0.5, " %"}, {"size", "Size", 1, 8, 1, 0.5, " px", true}}, {}, false},
        {"rgbsplit", "RGB Split", "Stylize", "Chromatic aberration: red and blue channels drift apart.",
         {{"amount", "Amount", 0, 100, 6, 0.5, " px", true}, {"angle", "Angle", -360, 360, 0, 1, "°"}}, {}, false},
        {"gradient", "Gradient Overlay", "Stylize", "Two-colour gradient over the layer.",
         {{"angle", "Angle", -360, 360, 90, 1, "°"}, {"opacity", "Opacity", 0, 100, 70, 1, " %"}},
         {{"color1", "Colour 1", K::Colour, "#ffff6a00", {}}, {"color2", "Colour 2", K::Colour, "#ffee0979", {}},
          {"mode", "Blend", K::Choice, "0", {"Normal", "Overlay", "Multiply", "Screen"}}}, false},
        {"shadow", "Drop Shadow", "Stylize", "Soft shadow behind the layer (best on text, logos and shapes).",
         {{"distance", "Distance", 0, 500, 12, 0.5, " px", true}, {"angle", "Angle", -360, 360, 45, 1, "°"},
          {"softness", "Softness", 0, 200, 14, 0.5, " px", true}, {"opacity", "Opacity", 0, 100, 70, 1, " %"}},
         {{"color", "Colour", K::Colour, "#ff000000", {}}}, false},
        {"colour", "Color Correction", "Color", "Exposure, contrast, saturation, white balance and hue.",
         {{"exposure", "Exposure", -4, 4, 0, 0.05, " EV"}, {"contrast", "Contrast", -100, 100, 0, 1, ""},
          {"brightness", "Brightness", -100, 100, 0, 1, ""}, {"gamma", "Gamma", 0.2, 5, 1, 0.05, ""},
          {"saturation", "Saturation", 0, 300, 100, 1, " %"}, {"temperature", "Temperature", -100, 100, 0, 1, ""},
          {"tint", "Tint", -100, 100, 0, 1, ""}, {"hue", "Hue", -180, 180, 0, 1, "°"}}, {}, false},
        {"lut", "LUT (.cube)", "Color", "Apply a colour-grading look from a .cube file.",
         {{"intensity", "Intensity", 0, 100, 100, 1, " %"}}, {{"file", "LUT file", K::File, "", {}}}, false},
        {"wave", "Wave Warp", "Distort", "Animated wave distortion.",
         {{"amplitude", "Amplitude", 0, 500, 12, 0.5, " px", true}, {"wavelength", "Wavelength", 1, 5000, 120, 1, " px", true},
          {"angle", "Direction", -360, 360, 0, 1, "°"}, {"speed", "Speed", -20, 20, 1, 0.1, " Hz"}}, {}, true},
    };
    return defs;
}

const EffectDef* findEffect(const QString& id)
{
    for (const EffectDef& d : effectRegistry())
        if (d.id == id)
            return &d;
    return nullptr;
}

void applyEffect(const QString& type, QImage& im, const ParamFn& p, const QJsonObject& s, const EffectContext& c)
{
    if (im.isNull())
        return;
    im = ensurePremultiplied(im);
    if (type == QLatin1String("blur")) fxBlur(im, p, c);
    else if (type == QLatin1String("lensblur")) fxLensBlur(im, p, c);
    else if (type == QLatin1String("dirblur")) fxDirectionalBlur(im, p, c);
    else if (type == QLatin1String("sharpen")) fxSharpen(im, p, c);
    else if (type == QLatin1String("glow") || type == QLatin1String("bloom")) fxGlow(im, p, c);
    else if (type == QLatin1String("rays")) fxLightRays(im, p, c);
    else if (type == QLatin1String("vignette")) fxVignette(im, p, c);
    else if (type == QLatin1String("grain")) fxGrain(im, p, c, false);
    else if (type == QLatin1String("noise")) fxGrain(im, p, c, true);
    else if (type == QLatin1String("rgbsplit")) fxRgbSplit(im, p, c);
    else if (type == QLatin1String("gradient")) fxGradient(im, p, s);
    else if (type == QLatin1String("shadow")) fxDropShadow(im, p, s, c);
    else if (type == QLatin1String("colour")) fxColour(im, p, c);
    else if (type == QLatin1String("lut")) fxLut(im, p, s);
    else if (type == QLatin1String("wave")) fxWave(im, p, c);
}

// ================================================================== LUT
bool loadCubeLut(const QString& path, int* size, QVector<float>* data, QString* error)
{
    struct Entry {
        qint64 mtime = 0;
        int size = 0;
        QVector<float> data;
        QString error;
    };
    static QMutex mutex;
    static QHash<QString, Entry> cache;
    if (path.isEmpty()) {
        if (error) *error = QStringLiteral("No LUT file chosen.");
        return false;
    }
    const QFileInfo fi(path);
    const qint64 mtime = fi.exists() ? fi.lastModified().toMSecsSinceEpoch() : -1;
    QMutexLocker lock(&mutex);
    auto it = cache.find(path);
    if (it == cache.end() || it->mtime != mtime) {
        Entry e;
        e.mtime = mtime;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            e.error = QStringLiteral("Cannot open the LUT file.");
        } else {
            QTextStream ts(&f);
            while (!ts.atEnd()) {
                const QString line = ts.readLine().trimmed();
                if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
                    continue;
                if (line.startsWith(QLatin1String("LUT_3D_SIZE"))) {
                    e.size = line.section(QLatin1Char(' '), -1).toInt();
                    continue;
                }
                if (line.at(0).isLetter())
                    continue; // TITLE, DOMAIN_MIN/MAX (0..1 assumed)
                const QStringList parts = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                if (parts.size() == 3)
                    for (const QString& v : parts)
                        e.data.push_back(v.toFloat());
            }
            if (e.size < 2 || e.size > 256 || e.data.size() != e.size * e.size * e.size * 3) {
                e.error = QStringLiteral("Not a valid 3D .cube LUT.");
                e.data.clear();
            }
        }
        it = cache.insert(path, e);
    }
    if (!it->error.isEmpty()) {
        if (error) *error = it->error;
        return false;
    }
    *size = it->size;
    *data = it->data;
    return true;
}

} // namespace mf
