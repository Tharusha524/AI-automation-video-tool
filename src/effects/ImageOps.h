#pragma once
// Fast, multi-threaded CPU image operations used by effects and transitions.
// All images are QImage::Format_ARGB32_Premultiplied.

#include <QImage>

#include <functional>

namespace mf::img {

// Runs fn(rowBegin, rowEnd) over [0, rows) split across CPU cores.
void parallelRows(int rows, const std::function<void(int, int)>& fn);

QImage ensurePremultiplied(const QImage& in);

// Gaussian-like blur (3 box passes), cost independent of radius.
// Large radii are processed at reduced resolution (visually identical).
void blur(QImage& image, double radius);
// Blur along one direction (motion-blur look).
void directionalBlur(QImage& image, double angleDeg, double length);
// A camera lens blur: every point becomes a round disc of `radius` (edges
// repeated, so the borders do not darken); bright parts count more and
// become round spots ("bokeh"). highlights 0..100.
void lensBlur(QImage& image, double radius, double highlights = 50);

// Bilinear sample at (x, y) with edge clamping; returns premultiplied ARGB.
quint32 sample(const QImage& image, double x, double y);

// Per-pixel helpers
inline int alphaOf(quint32 p) { return int(p >> 24); }
inline quint32 pack(int a, int r, int g, int b)
{
    return (quint32(a) << 24) | (quint32(r) << 16) | (quint32(g) << 8) | quint32(b);
}
inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

} // namespace mf::img
