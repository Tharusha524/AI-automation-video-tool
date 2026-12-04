#include "PortraitMotion.h"

#include <algorithm>
#include <cmath>

namespace mf::portrait {

namespace {

constexpr double kPi = 3.14159265358979323846;

double dist(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

QPointF mean(const QVector<QPointF>& p, std::initializer_list<int> idx)
{
    QPointF s;
    for (int i : idx)
        s += p[i];
    return s / double(idx.size());
}

// The eyes' middle and the mouth's middle: they give the face's up direction.
std::pair<QPointF, QPointF> eyesAndMouth(const QVector<QPointF>& p)
{
    if (p.size() >= 203)
        return {(mean(p, {0, 6, 12, 18}) + mean(p, {24, 30, 36, 42})) / 2, (p[48] + p[66]) / 2};
    if (p.size() >= 5)
        return {(p[0] + p[1]) / 2, (p[3] + p[4]) / 2};
    return {};
}

double ratio(const QVector<QPointF>& p, int a, int b, int c, int d)
{
    if (p.size() < 203)
        return 0;
    return dist(p[a], p[b]) / (dist(p[c], p[d]) + 1e-6);
}

} // namespace

QTransform FaceCrop::toCrop(int dsize) const
{
    const double s = size > 0 ? dsize / size : 1, c = std::cos(angle), si = std::sin(angle);
    const double t = dsize / 2.0;
    // As LivePortrait: x' = s(c x + si y) + ..., y' = s(-si x + c y) + ...
    return QTransform(s * c, -s * si, s * si, s * c, t - s * (c * center.x() + si * center.y()),
                      t - s * (-si * center.x() + c * center.y()));
}

FaceCrop cropFromLandmarks(const QVector<QPointF>& pts, double scale, double vx, double vy)
{
    FaceCrop f;
    if (pts.size() < 5)
        return f;
    const auto [eyes, mouth] = eyesAndMouth(pts);
    QPointF uy = mouth - eyes;
    const double l = std::hypot(uy.x(), uy.y());
    uy = l <= 1e-3 ? QPointF(0, 1) : uy / l;
    const QPointF ux(uy.y(), -uy.x());
    f.angle = std::acos(std::clamp(ux.x(), -1.0, 1.0));
    if (ux.y() < 0)
        f.angle = -f.angle;
    QPointF c0;
    for (const QPointF& p : pts)
        c0 += p;
    c0 /= double(pts.size());
    double minX = 1e18, minY = 1e18, maxX = -1e18, maxY = -1e18;
    for (const QPointF& p : pts) {
        const QPointF d = p - c0;
        const double rx = d.x() * ux.x() + d.y() * ux.y(), ry = d.x() * uy.x() + d.y() * uy.y();
        minX = std::min(minX, rx), maxX = std::max(maxX, rx);
        minY = std::min(minY, ry), maxY = std::max(maxY, ry);
    }
    const QPointF c1((minX + maxX) / 2, (minY + maxY) / 2);
    f.size = std::max(maxX - minX, maxY - minY) * scale;
    f.center = c0 + ux * c1.x() + uy * c1.y();
    f.center += ux * (vx * f.size) + uy * (vy * f.size);
    return f;
}

double headDegrees(const float* bins66)
{
    double top = bins66[0];
    for (int i = 1; i < 66; ++i)
        top = std::max(top, double(bins66[i]));
    double sum = 0, weighted = 0;
    for (int i = 0; i < 66; ++i) {
        const double e = std::exp(double(bins66[i]) - top);
        sum += e;
        weighted += e * i;
    }
    return weighted / sum * 3 - 97.5;
}

Mat3 rotation(double pitch, double yaw, double roll)
{
    const double x = pitch / 180 * kPi, y = yaw / 180 * kPi, z = roll / 180 * kPi;
    const Mat3 rx{1, 0, 0, 0, std::cos(x), -std::sin(x), 0, std::sin(x), std::cos(x)};
    const Mat3 ry{std::cos(y), 0, std::sin(y), 0, 1, 0, -std::sin(y), 0, std::cos(y)};
    const Mat3 rz{std::cos(z), -std::sin(z), 0, std::sin(z), std::cos(z), 0, 0, 0, 1};
    auto mul = [](const Mat3& a, const Mat3& b) {
        Mat3 r{};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                for (int k = 0; k < 3; ++k)
                    r[i * 3 + j] += a[i * 3 + k] * b[k * 3 + j];
        return r;
    };
    const Mat3 r = mul(mul(rz, ry), rx);
    return {r[0], r[3], r[6], r[1], r[4], r[7], r[2], r[5], r[8]}; // transposed
}

std::array<float, 63> transform(const Keypoints& k, double pitch, double yaw, double roll)
{
    const Mat3 r = rotation(pitch, yaw, roll);
    std::array<float, 63> out{};
    for (int n = 0; n < 21; ++n) {
        for (int j = 0; j < 3; ++j) {
            double v = 0;
            for (int i = 0; i < 3; ++i)
                v += k.kp[n * 3 + i] * r[i * 3 + j];
            v = (v + k.exp[n * 3 + j]) * k.scale;
            if (j < 2)
                v += k.t[j];
            out[n * 3 + j] = float(v);
        }
    }
    return out;
}

std::array<double, 2> eyeOpen(const QVector<QPointF>& p) { return {ratio(p, 6, 18, 0, 12), ratio(p, 30, 42, 24, 36)}; }

double mouthOpen(const QVector<QPointF>& p) { return ratio(p, 90, 102, 48, 66); }

QVector<Pose> motion(int frames, double fps, Liveliness how, double eyesOpen, const QVector<double>& loudness, unsigned seed)
{
    QVector<Pose> out(std::max(0, frames));
    if (frames <= 0 || fps <= 0)
        return out;
    const double length = frames / fps;
    const bool lively = how == Liveliness::Lively;
    // Whole cycles over the clip, so the last frame leads back into the first.
    auto cycles = [&](double period) { return std::max(1.0, std::round(length / period)); };
    const double cy = cycles(4.0), cp = cycles(3.0), cr = cycles(5.0);
    const double ay = lively ? 10 : 5, ap = lively ? 5 : 2.5, ar = lively ? 3 : 1.5;
    for (int i = 0; i < frames; ++i) {
        const double t = i / fps, phase = 2 * kPi * t / length;
        out[i].yaw = ay * std::sin(cy * phase);
        out[i].pitch = ap * std::sin(cp * phase + 0.6) - ap * std::sin(0.6); // starts and ends at 0
        out[i].roll = ar * std::sin(cr * phase);
    }
    // Blinks: the first after about a second, then every 2.5 to 4.5 s.
    unsigned state = seed * 2654435761u + 1;
    auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) / double(1u << 24);
    };
    const double blink = 0.25; // seconds
    for (double at = 0.8 + 0.6 * next(); at + blink < length; at += 2.5 + 2.0 * next())
        for (int i = std::max(0, int(std::floor(at * fps))); i < frames && i / fps <= at + blink; ++i) {
            const double u = (i / fps - at) / blink; // 0..1
            const double closed = std::clamp(1 - std::abs(2 * u - 1), 0.0, 1.0);
            out[i].eye = eyesOpen * (1 - closed);
        }
    // Talking: the mouth follows the voice (smoothed a little).
    if (!loudness.isEmpty()) {
        double level = 0;
        for (int i = 0; i < frames; ++i) {
            const double l = std::clamp(loudness.value(i), 0.0, 1.0);
            level = l > level ? l : 0.5 * level + 0.5 * l;
            out[i].mouth = 0.02 + 0.4 * level;
        }
    }
    return out;
}

QVector<QPointF> pointsInBox(const QRectF& f)
{
    auto at = [&](double x, double y) { return QPointF(f.left() + x * f.width(), f.top() + y * f.height()); };
    return {at(0.3, 0.42), at(0.7, 0.42), at(0.5, 0.6), at(0.35, 0.78), at(0.65, 0.78)};
}

namespace {

// A box filter along rows then columns (radius r), in place.
void boxBlur(std::vector<float>& v, int w, int h, int r)
{
    if (r <= 0)
        return;
    std::vector<float> tmp(v.size());
    for (int y = 0; y < h; ++y) {
        double s = 0;
        int n = 0;
        for (int x = -r; x <= r; ++x)
            if (x >= 0 && x < w)
                s += v[size_t(y) * w + x], ++n;
        for (int x = 0; x < w; ++x) {
            tmp[size_t(y) * w + x] = float(s / n);
            if (x - r >= 0)
                s -= v[size_t(y) * w + x - r], --n;
            if (x + r + 1 < w)
                s += v[size_t(y) * w + x + r + 1], ++n;
        }
    }
    for (int x = 0; x < w; ++x) {
        double s = 0;
        int n = 0;
        for (int y = -r; y <= r; ++y)
            if (y >= 0 && y < h)
                s += tmp[size_t(y) * w + x], ++n;
        for (int y = 0; y < h; ++y) {
            v[size_t(y) * w + x] = float(s / n);
            if (y - r >= 0)
                s -= tmp[size_t(y - r) * w + x], --n;
            if (y + r + 1 < h)
                s += tmp[size_t(y + r + 1) * w + x], ++n;
        }
    }
}

// The largest value within radius r (rows then columns).
void grow(std::vector<float>& v, int w, int h, int r)
{
    if (r <= 0)
        return;
    std::vector<float> tmp(v.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float m = 0;
            for (int i = std::max(0, x - r); i <= std::min(w - 1, x + r); ++i)
                m = std::max(m, v[size_t(y) * w + i]);
            tmp[size_t(y) * w + x] = m;
        }
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            float m = 0;
            for (int i = std::max(0, y - r); i <= std::min(h - 1, y + r); ++i)
                m = std::max(m, tmp[size_t(i) * w + x]);
            v[size_t(y) * w + x] = m;
        }
}

} // namespace

std::vector<float> smoothDepth(const std::vector<float>& raw, int w, int h, QSize picture)
{
    const int pw = picture.width(), ph = picture.height();
    if (w <= 0 || h <= 0 || raw.size() < size_t(w) * h || pw <= 0 || ph <= 0)
        return {};
    std::vector<float> sorted(raw.begin(), raw.begin() + ptrdiff_t(w) * h);
    std::sort(sorted.begin(), sorted.end());
    const float lo = sorted[sorted.size() * 2 / 100], hi = sorted[sorted.size() * 98 / 100];
    std::vector<float> d(size_t(w) * h);
    for (size_t i = 0; i < d.size(); ++i)
        d[i] = hi > lo ? std::clamp((raw[i] - lo) / (hi - lo), 0.0f, 1.0f) : 0.5f;
    const int r = std::max(1, std::max(w, h) / 80);
    grow(d, w, h, r);
    boxBlur(d, w, h, 2 * r);
    boxBlur(d, w, h, 2 * r);
    // Up to the picture size (bilinear).
    std::vector<float> out(size_t(pw) * ph);
    for (int y = 0; y < ph; ++y) {
        const double sy = std::clamp((y + 0.5) * h / ph - 0.5, 0.0, h - 1.0);
        const int y0 = int(sy), y1 = std::min(h - 1, y0 + 1);
        const double fy = sy - y0;
        for (int x = 0; x < pw; ++x) {
            const double sx = std::clamp((x + 0.5) * w / pw - 0.5, 0.0, w - 1.0);
            const int x0 = int(sx), x1 = std::min(w - 1, x0 + 1);
            const double fx = sx - x0;
            const double top = d[size_t(y0) * w + x0] * (1 - fx) + d[size_t(y0) * w + x1] * fx;
            const double bottom = d[size_t(y1) * w + x0] * (1 - fx) + d[size_t(y1) * w + x1] * fx;
            out[size_t(y) * pw + x] = float(top * (1 - fy) + bottom * fy);
        }
    }
    return out;
}

double pivotDepth(const std::vector<float>& depth, QSize picture, const QRectF& area)
{
    if (depth.size() < size_t(picture.width()) * picture.height() || depth.empty())
        return 1;
    std::vector<float> v;
    const QRect r = area.toAlignedRect().intersected(QRect(QPoint(0, 0), picture));
    if (!r.isEmpty()) {
        for (int y = r.top(); y <= r.bottom(); ++y)
            for (int x = r.left(); x <= r.right(); ++x)
                v.push_back(depth[size_t(y) * picture.width() + x]);
        std::nth_element(v.begin(), v.begin() + ptrdiff_t(v.size() / 2), v.end());
        return v[v.size() / 2];
    }
    v = depth;
    std::nth_element(v.begin(), v.begin() + ptrdiff_t(v.size() * 9 / 10), v.end());
    return v[v.size() * 9 / 10];
}

std::vector<float> focusFromDepth(const std::vector<float>& depth, double pivot)
{
    // Sharp down to a little behind the subject, fully soft well behind it.
    const double sharp = pivot - 0.08, soft = pivot - 0.45;
    std::vector<float> f(depth.size());
    for (size_t i = 0; i < depth.size(); ++i) {
        const double t = std::clamp((depth[i] - soft) / (sharp - soft), 0.0, 1.0);
        f[i] = float(t * t * (3 - 2 * t));
    }
    return f;
}

Drift drift(double t, double length, Liveliness how)
{
    Drift d;
    const double a = how == Liveliness::Lively ? 0.025 : 0.012;
    d.base = 1 + 2.4 * a;
    if (length <= 0)
        return d;
    const double cycles = std::max(1.0, std::round(length / 6.0));
    const double u = 2 * kPi * cycles * t / length;
    d.dx = a * std::sin(u);
    d.dy = 0.4 * a * std::sin(2 * u);
    d.zoom = 1 + 0.6 * a * (1 - std::cos(u)) / 2;
    return d;
}

QImage applyDrift(const QImage& src, const std::vector<float>& depth, double pivot, const Drift& d)
{
    const QImage in = src.convertToFormat(QImage::Format_RGB32);
    const int w = in.width(), h = in.height();
    if (depth.size() < size_t(w) * h)
        return in;
    QImage out(w, h, QImage::Format_RGB32);
    const double cx = w / 2.0, cy = h / 2.0, s = 1.0 / (d.base * d.zoom);
    const double mx = d.dx * w, my = d.dy * w;
    const uchar* bits = in.constBits();
    const qsizetype bpl = in.bytesPerLine();
    auto px = [&](int x, int y) { return reinterpret_cast<const QRgb*>(bits + y * bpl)[x]; };
    for (int y = 0; y < h; ++y) {
        QRgb* o = reinterpret_cast<QRgb*>(out.scanLine(y));
        const float* dep = depth.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x) {
            const double k = std::clamp(pivot - double(dep[x]), -0.3, 1.0); // far moves most
            const double sx = std::clamp(cx + (x + 0.5 - cx) * s - 0.5 - k * mx, 0.0, w - 1.001);
            const double sy = std::clamp(cy + (y + 0.5 - cy) * s - 0.5 - k * my, 0.0, h - 1.001);
            const int x0 = int(sx), y0 = int(sy);
            const double fx = sx - x0, fy = sy - y0;
            const QRgb a = px(x0, y0), b = px(x0 + 1, y0), c = px(x0, y0 + 1), e = px(x0 + 1, y0 + 1);
            auto mixc = [&](int ca, int cb, int cc, int ce) {
                return int((ca * (1 - fx) + cb * fx) * (1 - fy) + (cc * (1 - fx) + ce * fx) * fy + 0.5);
            };
            o[x] = qRgb(mixc(qRed(a), qRed(b), qRed(c), qRed(e)), mixc(qGreen(a), qGreen(b), qGreen(c), qGreen(e)),
                        mixc(qBlue(a), qBlue(b), qBlue(c), qBlue(e)));
        }
    }
    return out;
}

} // namespace mf::portrait
