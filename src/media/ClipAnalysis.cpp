#include "ClipAnalysis.h"

#include <QSet>

#include "VideoDecoder.h"

#include <QJsonArray>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace mf {

namespace {

float clamp01(double v) { return float(std::clamp(v, 0.0, 1.0)); }

double smooth(double x, double a, double b)
{
    const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

// Small grey image for motion and shot changes.
struct Thumb {
    int w = 0, h = 0;
    std::vector<float> y;          // luma 0..1
    std::array<float, 64> hist{};  // 4x4x4 RGB histogram (normalised)
};

Thumb makeThumb(const QImage& src)
{
    const QImage img = src.scaled(80, 80, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    Thumb t;
    t.w = img.width();
    t.h = img.height();
    t.y.resize(size_t(t.w) * t.h);
    for (int y = 0; y < t.h; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        for (int x = 0; x < t.w; ++x) {
            const QRgb p = row[x];
            t.y[size_t(y) * t.w + x] = (0.299f * qRed(p) + 0.587f * qGreen(p) + 0.114f * qBlue(p)) / 255.0f;
            t.hist[size_t((qRed(p) >> 6) * 16 + (qGreen(p) >> 6) * 4 + (qBlue(p) >> 6))] += 1.0f;
        }
    }
    const float n = float(std::max(1, t.w * t.h));
    for (float& v : t.hist)
        v /= n;
    return t;
}

// Global shift (dx, dy) from a to b, and the difference left after aligning.
// agreeX / agreeY: how many of the 9 blocks moved like the median (the
// movement is only trusted when most of the picture agrees).
void alignThumbs(const Thumb& a, const Thumb& b, int& bestDx, int& bestDy, double& residual, int& agreeX, int& agreeY)
{
    bestDx = bestDy = 0;
    agreeX = agreeY = 0;
    residual = 1;
    if (a.w != b.w || a.h != b.h || a.w < 16)
        return;
    constexpr int R = 10; // up to 1/8 of the width between samples
    // Mean difference of the region [x0,x1)x[y0,y1) of a against b moved by (dx, dy).
    auto sadOf = [&](int x0, int x1, int y0, int y1, int dx, int dy) {
        double sad = 0;
        int n = 0;
        for (int y = y0; y < y1; ++y)
            for (int x = x0; x < x1; ++x) {
                sad += std::abs(a.y[size_t(y) * a.w + x] - b.y[size_t(y + dy) * b.w + x + dx]);
                ++n;
            }
        return sad / std::max(1, n);
    };
    // The camera moves the whole picture: each of 3x3 blocks finds its own
    // shift and the camera shift is their median (a moving subject in one
    // part of the picture isn't camera movement).
    QVector<int> xs, ys;
    for (int by = 0; by < 3; ++by)
        for (int bx = 0; bx < 3; ++bx) {
            const int x0 = R + (a.w - 2 * R) * bx / 3, x1 = R + (a.w - 2 * R) * (bx + 1) / 3;
            const int y0 = R + (a.h - 2 * R) * by / 3, y1 = R + (a.h - 2 * R) * (by + 1) / 3;
            if (x1 - x0 < 4 || y1 - y0 < 4)
                continue;
            double best = 1e9;
            int bdx = 0, bdy = 0;
            for (int dy = -R; dy <= R; ++dy)
                for (int dx = -R; dx <= R; ++dx) {
                    // Small preference for "no movement" (flat areas match anywhere).
                    const double sad = sadOf(x0, x1, y0, y1, dx, dy) + 0.0006 * (std::abs(dx) + std::abs(dy));
                    if (sad < best) {
                        best = sad;
                        bdx = dx;
                        bdy = dy;
                    }
                }
            xs << bdx;
            ys << bdy;
        }
    if (xs.isEmpty())
        return;
    QVector<int> sx = xs, sy = ys;
    std::sort(sx.begin(), sx.end());
    std::sort(sy.begin(), sy.end());
    bestDx = sx[sx.size() / 2];
    bestDy = sy[sy.size() / 2];
    for (int i = 0; i < xs.size(); ++i) {
        agreeX += std::abs(xs[i] - bestDx) <= 1;
        agreeY += std::abs(ys[i] - bestDy) <= 1;
    }
    residual = sadOf(R, a.w - R, R, a.h - R, bestDx, bestDy);
}

double histDistance(const Thumb& a, const Thumb& b)
{
    double d = 0;
    for (size_t i = 0; i < a.hist.size(); ++i)
        d += std::abs(a.hist[i] - b.hist[i]);
    return d / 2; // 0 = same colours, 1 = nothing in common
}

} // namespace

MomentSample scorePicture(const QImage& src)
{
    MomentSample s;
    if (src.isNull())
        return s;
    const QImage img = (src.width() > 320 || src.height() > 320 ? src.scaled(320, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                                                  : src)
                           .convertToFormat(QImage::Format_RGB32);
    const int w = img.width(), h = img.height();
    std::vector<float> y(size_t(w) * h);
    double sum = 0, sum2 = 0, rg = 0, rg2 = 0, yb = 0, yb2 = 0;
    int clipped = 0;
    for (int j = 0; j < h; ++j) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(j));
        for (int i = 0; i < w; ++i) {
            const double r = qRed(row[i]) / 255.0, g = qGreen(row[i]) / 255.0, b = qBlue(row[i]) / 255.0;
            const double l = 0.299 * r + 0.587 * g + 0.114 * b;
            y[size_t(j) * w + i] = float(l * 255.0);
            sum += l;
            sum2 += l * l;
            const double a = r - g, c = 0.5 * (r + g) - b;
            rg += a;
            rg2 += a * a;
            yb += c;
            yb2 += c * c;
            clipped += (l < 0.03 || l > 0.97);
        }
    }
    const double n = double(std::max(1, w * h));
    const double mean = sum / n, sd = std::sqrt(std::max(0.0, sum2 / n - mean * mean));
    // Sharpness: variance of the Laplacian (edges and fine detail).
    double lap = 0, lap2 = 0;
    int ln = 0;
    for (int j = 1; j < h - 1; ++j)
        for (int i = 1; i < w - 1; ++i) {
            const size_t k = size_t(j) * w + i;
            const double v = 4.0 * y[k] - y[k - 1] - y[k + 1] - y[k - size_t(w)] - y[k + size_t(w)];
            lap += v;
            lap2 += v * v;
            ++ln;
        }
    const double lapVar = ln ? lap2 / ln - (lap / ln) * (lap / ln) : 0;
    s.sharpness = clamp01(smooth(std::log10(1 + lapVar), std::log10(1 + 15.0), std::log10(1 + 600.0)));
    // Exposure: not too dark / bright, not much clipped.
    const double off = std::max(0.0, std::abs(mean - 0.48) - 0.15);
    s.exposure = clamp01((1.0 - off / 0.3) * (1.0 - std::clamp(clipped / n - 0.25, 0.0, 0.5)));
    // Colour: contrast + colourfulness (Hasler & Suesstrunk).
    const double mrg = rg / n, myb = yb / n;
    const double srg = std::sqrt(std::max(0.0, rg2 / n - mrg * mrg)), syb = std::sqrt(std::max(0.0, yb2 / n - myb * myb));
    const double colourful = std::sqrt(srg * srg + syb * syb) + 0.3 * std::sqrt(mrg * mrg + myb * myb);
    s.colour = clamp01(0.6 * std::clamp(sd / 0.22, 0.0, 1.0) + 0.4 * std::clamp(colourful / 0.35, 0.0, 1.0));
    s.steadiness = 1;
    s.activity = 0.3f;
    s.score = clamp01(0.35 * s.sharpness + 0.2 * s.exposure + 0.15 * s.colour + 0.2 * s.steadiness + 0.1 * s.activity);
    return s;
}

ClipAnalysis analyseClip(const QString& path, bool isVideo, const std::atomic<bool>* cancel,
                         const std::function<void(double)>& progress)
{
    ClipAnalysis a;
    if (!isVideo) {
        const QImage img(path);
        if (img.isNull())
            return a;
        a.samples = {scorePicture(img)};
        a.quality = a.samples[0].score;
        a.valid = true;
        return a;
    }
    VideoDecoder dec;
    if (!dec.open(path, 4))
        return a;
    a.duration = dec.duration();
    const double secs = time::toSeconds(a.duration);
    if (secs <= 0)
        return a;
    a.sampleRate = secs > 600 ? 1 : secs > 120 ? 2 : 4;
    // Big or long clips (phone / drone 4K, HEVC): decoding every frame is
    // slow (a 97 s 3K HEVC clip took 3 minutes). When the keyframes come
    // often (every second or more often), only they are decoded - about ten
    // times faster - and they are the samples.
    const QSize size = dec.displaySize();
    bool keyframes = false;
    if (double(size.width()) * size.height() > 2.2e6 || secs > 90) {
        dec.setKeyframesOnly(true);
        QSet<Flicks> seen;
        const Flicks probe = std::min<Flicks>(a.duration, 4 * kFlicksPerSecond);
        Flicks pts = 0;
        for (Flicks t = 0; t < probe; t += kFlicksPerSecond / 10) {
            if (dec.frameAt(t, QSize(32, 32), &pts).isNull())
                break;
            seen.insert(pts);
        }
        const double perSecond = double(seen.size()) / std::max(0.5, time::toSeconds(probe));
        if (perSecond >= 0.95) {
            keyframes = true;
            a.sampleRate = std::min<double>(a.sampleRate, std::clamp(std::floor(perSecond + 0.05), 1.0, 4.0));
        } else if (!dec.open(path, 4)) { // keyframes too far apart: every frame after all
            return a;
        }
    }
    const Flicks step = time::fromSeconds(1.0 / a.sampleRate);
    // Keyframes: ask a little after the sample time, so a keyframe that is a
    // hair late (0.5005 s for 0.5 s) is still the one used.
    const Flicks ask = keyframes ? step * 45 / 100 : 0;
    std::vector<Thumb> thumbs;
    QVector<std::pair<int, int>> shifts;
    QVector<double> residuals, hists;
    for (Flicks t = 0; t < a.duration; t += step) {
        if (cancel && cancel->load())
            return {};
        const QImage f = dec.frameAt(t + ask, QSize(320, 320));
        if (f.isNull())
            break;
        MomentSample s = scorePicture(f);
        s.time = t;
        a.samples.push_back(s);
        thumbs.push_back(makeThumb(f));
        int dx = 0, dy = 0, agreeX = 9, agreeY = 9;
        double res = 0;
        if (thumbs.size() > 1)
            alignThumbs(thumbs[thumbs.size() - 2], thumbs.back(), dx, dy, res, agreeX, agreeY);
        // Not the whole picture moving the same way: no reliable camera
        // movement, keep the previous one (no jitter counted).
        if (agreeX < 6 && !shifts.isEmpty())
            dx = shifts.back().first;
        if (agreeY < 6 && !shifts.isEmpty())
            dy = shifts.back().second;
        shifts.push_back({dx, dy});
        residuals.push_back(res);
        hists.push_back(thumbs.size() > 1 ? histDistance(thumbs[thumbs.size() - 2], thumbs.back()) : 0.0);
        if (progress)
            progress(std::min(1.0, time::toSeconds(t) / secs));
    }
    if (a.samples.isEmpty())
        return a;
    // Shot changes: the colours change a lot, or the picture suddenly stops
    // matching (even after following the camera movement) for one step only.
    for (int i = 1; i < residuals.size(); ++i) {
        QVector<double> around;
        for (int k = std::max(1, i - 4); k <= std::min(int(residuals.size()) - 1, i + 4); ++k)
            if (k != i)
                around << residuals[k];
        std::sort(around.begin(), around.end());
        const double median = around.isEmpty() ? 0.0 : around[around.size() / 2];
        const bool spike = residuals[i] > 0.15 && residuals[i] > 3.0 * median + 0.03;
        if (hists[i] > 0.4 || spike)
            a.cuts.push_back(a.samples[i].time - step / 2);
    }
    // Steadiness: jerky changes of the camera movement within ~1 s (a smooth
    // pan is fine, shaking isn't). Activity: change left after aligning.
    const int n = int(a.samples.size());
    const int win = std::max(1, int(std::lround(a.sampleRate / 2)));
    for (int i = 0; i < n; ++i) {
        double jitter = 0;
        int cnt = 0;
        for (int k = std::max(2, i - win); k <= std::min(n - 1, i + win); ++k) {
            // Don't count a shot change as shake.
            const Flicks tk = a.samples[k].time;
            bool cut = false;
            for (Flicks c : a.cuts)
                cut = cut || (c > tk - 2 * step && c < tk + step / 2);
            if (cut)
                continue;
            const double ddx = shifts[k].first - shifts[k - 1].first, ddy = shifts[k].second - shifts[k - 1].second;
            jitter += std::sqrt(ddx * ddx + ddy * ddy);
            ++cnt;
        }
        MomentSample& s = a.samples[i];
        s.steadiness = clamp01(1.0 - (cnt ? jitter / cnt : 0.0) / 3.0);
        s.activity = clamp01(i > 0 ? residuals[i] / 0.06 : 0.3);
        s.score = clamp01(0.35 * s.sharpness + 0.2 * s.exposure + 0.15 * s.colour + 0.2 * s.steadiness + 0.1 * s.activity);
    }
    QVector<float> scores;
    for (const MomentSample& s : a.samples)
        scores << s.score;
    std::sort(scores.begin(), scores.end(), std::greater<float>());
    const int top = std::max(1, int(scores.size() * 0.3));
    double q = 0;
    for (int i = 0; i < top; ++i)
        q += scores[i];
    a.quality = q / top;
    a.valid = true;
    if (progress)
        progress(1.0);
    return a;
}

const FrameFaces* ClipAnalysis::facesAt(Flicks t) const
{
    const FrameFaces* best = nullptr;
    for (const FrameFaces& f : faces)
        if (!best || std::abs(f.time - t) < std::abs(best->time - t))
            best = &f;
    return best;
}

double ClipAnalysis::effectiveScore(int i) const
{
    const double q = samples[i].score;
    if (relevance.size() != samples.size())
        return q;
    const double gate = smooth(q, 0.25, 0.45); // unusable pictures never win
    return gate * (0.35 * q + 0.65 * relevance[i]);
}

double ClipAnalysis::scoreOf(Flicks start, Flicks length) const
{
    double sum = 0, mn = 1;
    int n = 0;
    for (int i = 0; i < samples.size(); ++i)
        if (samples[i].time >= start && samples[i].time < start + length) {
            const double v = effectiveScore(i);
            sum += v;
            mn = std::min(mn, v);
            ++n;
        }
    if (n == 0)
        return 0;
    // A single bad moment (blur, flash) spoils a scene: count the worst too.
    return 0.7 * (sum / n) + 0.3 * mn;
}

Flicks ClipAnalysis::bestStart(Flicks length) const
{
    if (!valid || samples.size() < 2 || length >= duration)
        return 0;
    const Flicks last = duration - length;
    const Flicks margin = kFlicksPerSecond / 10;
    auto crossesCut = [&](Flicks s) {
        for (Flicks c : cuts)
            if (c > s + margin && c < s + length - margin)
                return true;
        return false;
    };
    Flicks best = 0;
    double bestValue = -1e9;
    for (int pass = 0; pass < 2 && bestValue < -1e8; ++pass) {
        // Candidate starts: every sample (below), and right after each shot change.
        for (const MomentSample& s : samples) {
            const Flicks start = s.time;
            if (start > last || (pass == 0 && crossesCut(start)))
                continue;
            double v = scoreOf(start, length);
            v -= 0.02 * std::abs(time::toSeconds(start + length / 2) - time::toSeconds(duration) / 2) /
                 std::max(1.0, time::toSeconds(duration)); // equal: prefer the middle
            if (start < kFlicksPerSecond * 3 / 10)
                v -= 0.03; // the first moment of a recording is often shaky
            if (v > bestValue) {
                bestValue = v;
                best = start;
            }
        }
        for (Flicks c : cuts) {
            const Flicks start = c + margin;
            if (start > last || (pass == 0 && crossesCut(start)))
                continue;
            const double v = scoreOf(start, length);
            if (v > bestValue) {
                bestValue = v;
                best = start;
            }
        }
    }
    return std::clamp<Flicks>(best, 0, std::max<Flicks>(0, last));
}

QJsonObject ClipAnalysis::toJson() const
{
    QJsonArray s;
    for (const MomentSample& m : samples)
        s.append(QJsonArray{QString::number(m.time), m.sharpness, m.exposure, m.colour, m.steadiness, m.activity, m.score});
    QJsonArray c;
    for (Flicks t : cuts)
        c.append(QString::number(t));
    QJsonArray e;
    for (float v : embedding)
        e.append(double(v));
    // Frame descriptions: compact (base64 float32).
    QJsonArray ft, fe;
    for (int i = 0; i < frameTimes.size() && i < frameEmbeddings.size(); ++i) {
        ft.append(QString::number(frameTimes[i]));
        const QVector<float>& v = frameEmbeddings[i];
        fe.append(QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(v.constData()), v.size() * qsizetype(sizeof(float))).toBase64()));
    }
    QJsonArray fc;
    for (const FrameFaces& f : faces)
        fc.append(QJsonArray{QString::number(f.time), f.count, f.main.x(), f.main.y(), f.main.width(), f.main.height(), f.smile});
    return {{"v", 1}, {"valid", valid}, {"duration", QString::number(duration)}, {"rate", sampleRate},
            {"samples", s}, {"cuts", c}, {"quality", quality}, {"embedding", e}, {"frameTimes", ft}, {"frameEmb", fe},
            {"faces", fc}, {"facesDone", facesDone}};
}

ClipAnalysis ClipAnalysis::fromJson(const QJsonObject& o)
{
    ClipAnalysis a;
    if (o.value("v").toInt() != 1)
        return a;
    a.valid = o.value("valid").toBool();
    a.duration = o.value("duration").toString().toLongLong();
    a.sampleRate = o.value("rate").toDouble(4);
    for (const QJsonValue& v : o.value("samples").toArray()) {
        const QJsonArray x = v.toArray();
        if (x.size() < 7)
            continue;
        MomentSample m;
        m.time = x[0].toString().toLongLong();
        m.sharpness = float(x[1].toDouble());
        m.exposure = float(x[2].toDouble());
        m.colour = float(x[3].toDouble());
        m.steadiness = float(x[4].toDouble());
        m.activity = float(x[5].toDouble());
        m.score = float(x[6].toDouble());
        a.samples.push_back(m);
    }
    for (const QJsonValue& v : o.value("cuts").toArray())
        a.cuts.push_back(v.toString().toLongLong());
    a.quality = o.value("quality").toDouble();
    for (const QJsonValue& v : o.value("embedding").toArray())
        a.embedding.push_back(float(v.toDouble()));
    for (const QJsonValue& v : o.value("faces").toArray()) {
        const QJsonArray x = v.toArray();
        if (x.size() < 7)
            continue;
        FrameFaces f;
        f.time = x[0].toString().toLongLong();
        f.count = x[1].toInt();
        f.main = QRectF(x[2].toDouble(), x[3].toDouble(), x[4].toDouble(), x[5].toDouble());
        f.smile = float(x[6].toDouble());
        a.faces.push_back(f);
    }
    a.facesDone = o.value("facesDone").toBool();
    const QJsonArray ft = o.value("frameTimes").toArray(), fe = o.value("frameEmb").toArray();
    for (int i = 0; i < ft.size() && i < fe.size(); ++i) {
        const QByteArray raw = QByteArray::fromBase64(fe[i].toString().toLatin1());
        QVector<float> v(raw.size() / qsizetype(sizeof(float)));
        std::memcpy(v.data(), raw.constData(), size_t(v.size()) * sizeof(float));
        a.frameTimes.push_back(ft[i].toString().toLongLong());
        a.frameEmbeddings.push_back(v);
    }
    return a;
}

} // namespace mf
