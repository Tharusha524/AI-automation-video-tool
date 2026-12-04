#include "ImageOps.h"

#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace mf::img {

void parallelRows(int rows, const std::function<void(int, int)>& fn)
{
    if (rows <= 0)
        return;
    static const int forced = qEnvironmentVariableIntValue("MF_THREADS"); // diagnostics
    const int threads = forced > 0 ? forced : std::max(1, QThread::idealThreadCount());
    const int chunks = std::min(rows, threads * 2);
    if (chunks <= 1 || rows < 64) {
        fn(0, rows);
        return;
    }
    static QThreadPool pool; // separate from the UI's global pool
    pool.setMaxThreadCount(threads);
    std::vector<int> idx(static_cast<size_t>(chunks));
    for (int i = 0; i < chunks; ++i)
        idx[size_t(i)] = i;
    QtConcurrent::blockingMap(&pool, idx, [&](int c) {
        const int b = int(qint64(rows) * c / chunks);
        const int e = int(qint64(rows) * (c + 1) / chunks);
        fn(b, e);
    });
}

QImage ensurePremultiplied(const QImage& in)
{
    return in.format() == QImage::Format_ARGB32_Premultiplied ? in
                                                              : in.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

namespace {

// Box sizes whose three passes approximate a Gaussian of the given sigma.
void boxesForGauss(double sigma, int sizes[3])
{
    const double ideal = std::sqrt(12.0 * sigma * sigma / 3.0 + 1.0);
    int wl = int(std::floor(ideal));
    if (wl % 2 == 0)
        --wl;
    const int wu = wl + 2;
    const double mIdeal = (12 * sigma * sigma - 3 * wl * wl - 12 * wl - 9) / (-4.0 * wl - 4.0);
    const int m = int(std::lround(mIdeal));
    for (int i = 0; i < 3; ++i)
        sizes[i] = i < m ? wl : wu;
}

// Horizontal box blur of radius r on every row. Running sums over an
// edge-padded copy of the row (no bounds checks in the inner loop) and a
// fixed-point reciprocal instead of four divisions per pixel.
void boxBlurRows(QImage& image, int r)
{
    if (r <= 0)
        return;
    const int w = image.width();
    const int h = image.height();
    const int span = 2 * r + 1;
    const quint32 inv = (1u << 16) / quint32(span);
    image.bits(); // un-share before parallel writes (copy-on-write is not thread-safe)
    parallelRows(h, [&](int y0, int y1) {
        std::vector<quint32> pad(static_cast<size_t>(w + 2 * r + 1));
        for (int y = y0; y < y1; ++y) {
            auto* row = reinterpret_cast<quint32*>(image.scanLine(y));
            for (int i = 0; i < r; ++i) {
                pad[size_t(i)] = row[0];
                pad[size_t(w + r + i)] = row[w - 1];
            }
            pad[size_t(w + 2 * r)] = row[w - 1];
            std::copy(row, row + w, pad.begin() + r);
            quint32 sa = 0, sr = 0, sg = 0, sb = 0;
            for (int i = 0; i < span; ++i) {
                const quint32 p = pad[size_t(i)];
                sa += p >> 24;
                sr += (p >> 16) & 255;
                sg += (p >> 8) & 255;
                sb += p & 255;
            }
            const quint32* out = pad.data();
            const quint32* in = pad.data() + span;
            for (int x = 0; x < w; ++x) {
                row[x] = (((sa * inv + 32768u) >> 16) << 24) | (((sr * inv + 32768u) >> 16) << 16) |
                         (((sg * inv + 32768u) >> 16) << 8) | ((sb * inv + 32768u) >> 16);
                const quint32 o = out[x], n = in[x];
                sa += (n >> 24) - (o >> 24);
                sr += ((n >> 16) & 255) - ((o >> 16) & 255);
                sg += ((n >> 8) & 255) - ((o >> 8) & 255);
                sb += (n & 255) - (o & 255);
            }
        }
    });
}

// Cache-friendly transpose in 32x32 tiles.
QImage transposed(const QImage& in)
{
    QImage out(in.height(), in.width(), QImage::Format_ARGB32_Premultiplied);
    const int w = in.width();
    const int h = in.height();
    constexpr int T = 32;
    const int tileRows = (w + T - 1) / T;
    uchar* base = out.bits(); // raw pointer taken once, before going parallel
    const qsizetype bpl = out.bytesPerLine();
    parallelRows(tileRows, [&](int t0, int t1) {
        for (int tx = t0; tx < t1; ++tx) {
            const int x0 = tx * T, x1 = std::min(w, x0 + T);
            for (int y0 = 0; y0 < h; y0 += T) {
                const int y1 = std::min(h, y0 + T);
                for (int y = y0; y < y1; ++y) {
                    const auto* src = reinterpret_cast<const quint32*>(in.constScanLine(y));
                    for (int x = x0; x < x1; ++x)
                        reinterpret_cast<quint32*>(base + bpl * x)[y] = src[x];
                }
            }
        }
    });
    return out;
}

void gaussianInPlace(QImage& image, double radius)
{
    const double sigma = std::max(0.3, radius / 2.0);
    int boxes[3];
    boxesForGauss(sigma, boxes);
    for (int i = 0; i < 3; ++i)
        boxBlurRows(image, (boxes[i] - 1) / 2);
    image = transposed(image);
    for (int i = 0; i < 3; ++i)
        boxBlurRows(image, (boxes[i] - 1) / 2);
    image = transposed(image);
}
} // namespace

void blur(QImage& image, double radius)
{
    if (radius < 0.5 || image.isNull())
        return;
    image = ensurePremultiplied(image);
    // Big blurs at reduced size: much faster, no visible difference.
    // Sigma >= ~2.5 px survives a 2x reduction without visible change.
    const int factor = radius >= 28 ? 4 : radius >= 10 ? 2 : 1;
    if (factor == 1) {
        gaussianInPlace(image, radius);
        return;
    }
    const QSize full = image.size();
    QImage small = image.scaled(std::max(1, full.width() / factor), std::max(1, full.height() / factor),
                                Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    small = ensurePremultiplied(small);
    gaussianInPlace(small, radius / factor);
    image = ensurePremultiplied(small.scaled(full, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
}

quint32 sample(const QImage& image, double x, double y)
{
    const int w = image.width(), h = image.height();
    x = std::clamp(x, 0.0, double(w - 1));
    y = std::clamp(y, 0.0, double(h - 1));
    const int x0 = int(x), y0 = int(y);
    const int x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
    const double fx = x - x0, fy = y - y0;
    const auto* r0 = reinterpret_cast<const quint32*>(image.constScanLine(y0));
    const auto* r1 = reinterpret_cast<const quint32*>(image.constScanLine(y1));
    const quint32 p[4] = {r0[x0], r0[x1], r1[x0], r1[x1]};
    const double wgt[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
    double c[4] = {0, 0, 0, 0};
    for (int i = 0; i < 4; ++i) {
        c[0] += wgt[i] * (p[i] >> 24);
        c[1] += wgt[i] * ((p[i] >> 16) & 255);
        c[2] += wgt[i] * ((p[i] >> 8) & 255);
        c[3] += wgt[i] * (p[i] & 255);
    }
    return pack(int(c[0] + 0.5), int(c[1] + 0.5), int(c[2] + 0.5), int(c[3] + 0.5));
}

void directionalBlur(QImage& image, double angleDeg, double length)
{
    if (length < 1.0 || image.isNull())
        return;
    image = ensurePremultiplied(image);
    const QImage src = image;
    image.bits(); // un-share before parallel writes (copy-on-write is not thread-safe)
    const double a = angleDeg * std::numbers::pi / 180.0;
    const double dx = std::cos(a), dy = std::sin(a);
    const int n = std::clamp(int(length), 2, 48);
    parallelRows(image.height(), [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* row = reinterpret_cast<quint32*>(image.scanLine(y));
            for (int x = 0; x < image.width(); ++x) {
                int s[4] = {0, 0, 0, 0};
                for (int i = 0; i < n; ++i) {
                    const double t = (double(i) / (n - 1) - 0.5) * length;
                    const quint32 p = sample(src, x + dx * t, y + dy * t);
                    s[0] += int(p >> 24);
                    s[1] += int((p >> 16) & 255);
                    s[2] += int((p >> 8) & 255);
                    s[3] += int(p & 255);
                }
                row[x] = pack(s[0] / n, s[1] / n, s[2] / n, s[3] / n);
            }
        }
    });
}

void lensBlur(QImage& image, double radius, double highlights)
{
    if (radius < 0.5 || image.isNull())
        return;
    image = ensurePremultiplied(image);
    const QSize full = image.size();
    // A round lens shape needs about 10 pixels of radius; bigger blurs run at
    // reduced size (the result is soft anyway).
    const int factor = std::max(1, int(radius / 10.0));
    QImage src = factor > 1 ? ensurePremultiplied(image.scaled(std::max(1, full.width() / factor), std::max(1, full.height() / factor),
                                                               Qt::IgnoreAspectRatio, Qt::SmoothTransformation))
                            : image;
    const int w = src.width(), h = src.height();
    const double r = radius / factor;
    const int rr = int(r), pad = rr + 2, pw = w + 2 * pad;
    // Each row of the disc: its half width (whole pixels and the part-pixel at the ends).
    std::vector<int> whole(size_t(2 * rr + 1));
    std::vector<float> part(size_t(2 * rr + 1));
    double total = 0;
    for (int dy = -rr; dy <= rr; ++dy) {
        const double hw = std::sqrt(std::max(0.0, r * r - double(dy) * dy));
        whole[size_t(dy + rr)] = std::min(rr, int(hw));
        part[size_t(dy + rr)] = float(std::min(1.0, hw - whole[size_t(dy + rr)]));
        total += 2 * whole[size_t(dy + rr)] + 1 + 2 * part[size_t(dy + rr)];
    }
    // Bright parts count more, like light through a lens: they become round spots.
    const float boost = float(std::clamp(highlights, 0.0, 100.0) / 100.0 * 4.0);
    // Per row: the colours (edges repeated) and their running sums.
    std::vector<float> px(size_t(h) * pw * 4), sum(size_t(h) * (pw + 1) * 4);
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            const auto* row = reinterpret_cast<const quint32*>(src.constScanLine(y));
            float* p = &px[size_t(y) * pw * 4];
            for (int j = 0; j < pw; ++j) {
                const quint32 v = row[std::clamp(j - pad, 0, w - 1)];
                const float a = float(v >> 24), cr = float((v >> 16) & 255), cg = float((v >> 8) & 255), cb = float(v & 255);
                float k = 1;
                if (boost > 0 && a > 0) {
                    const float t = std::clamp((std::max({cr, cg, cb}) / a - 0.8f) / 0.2f, 0.0f, 1.0f);
                    k = 1 + boost * t * t;
                }
                p[j * 4] = a;
                p[j * 4 + 1] = cr * k;
                p[j * 4 + 2] = cg * k;
                p[j * 4 + 3] = cb * k;
            }
            float* s = &sum[size_t(y) * (pw + 1) * 4];
            s[0] = s[1] = s[2] = s[3] = 0;
            for (int j = 0; j < pw; ++j)
                for (int c = 0; c < 4; ++c)
                    s[(j + 1) * 4 + c] = s[j * 4 + c] + p[j * 4 + c];
        }
    });
    QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
    parallelRows(h, [&](int y0, int y1) {
        for (int y = y0; y < y1; ++y) {
            auto* row = reinterpret_cast<quint32*>(out.scanLine(y));
            for (int x = 0; x < w; ++x) {
                float acc[4] = {0, 0, 0, 0};
                for (int dy = -rr; dy <= rr; ++dy) {
                    const int yy = std::clamp(y + dy, 0, h - 1), n = whole[size_t(dy + rr)];
                    const float f = part[size_t(dy + rr)];
                    const float* s = &sum[size_t(yy) * (pw + 1) * 4];
                    const float* p = &px[size_t(yy) * pw * 4];
                    const int a = x - n + pad, b = x + n + pad + 1, l = x - n - 1 + pad, rgt = x + n + 1 + pad;
                    for (int c = 0; c < 4; ++c)
                        acc[c] += s[b * 4 + c] - s[a * 4 + c] + f * (p[l * 4 + c] + p[rgt * 4 + c]);
                }
                const int al = clamp255(int(acc[0] / total + 0.5f));
                row[x] = pack(al, std::min(al, int(acc[1] / total + 0.5f)), std::min(al, int(acc[2] / total + 0.5f)),
                              std::min(al, int(acc[3] / total + 0.5f)));
            }
        }
    });
    image = factor > 1 ? ensurePremultiplied(out.scaled(full, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)) : out;
}

} // namespace mf::img
