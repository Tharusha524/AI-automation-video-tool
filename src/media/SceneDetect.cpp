#include "SceneDetect.h"

#include "AudioDecoder.h"
#include "VideoDecoder.h"

#include <QImage>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mf {

namespace {
// 4x4x4 RGB histogram of a small frame, normalised to sum 1.
std::vector<double> histogram(const QImage& img)
{
    std::vector<double> h(64, 0.0);
    const QImage im = img.convertToFormat(QImage::Format_RGB32);
    int n = 0;
    for (int y = 0; y < im.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(im.constScanLine(y));
        for (int x = 0; x < im.width(); ++x, ++n)
            h[size_t((qRed(row[x]) >> 6) * 16 + (qGreen(row[x]) >> 6) * 4 + (qBlue(row[x]) >> 6))] += 1.0;
    }
    for (double& v : h)
        v /= std::max(1, n);
    return h;
}

double distance(const std::vector<double>& a, const std::vector<double>& b)
{
    double d = 0;
    for (size_t i = 0; i < a.size(); ++i)
        d += std::abs(a[i] - b[i]);
    return d / 2.0; // 0 = same colours, 1 = completely different
}
} // namespace

QVector<Flicks> detectSceneCuts(const QString& path, Flicks start, Flicks duration, const std::atomic<bool>* cancel,
                                const std::function<void(double)>& progress, double minShotSeconds)
{
    QVector<Flicks> cuts;
    VideoDecoder dec;
    if (!dec.open(path, 2))
        return cuts;
    // Sample every decoded frame (frameAt walks forward without seeking).
    QVector<std::pair<Flicks, double>> diffs; // frame time, change from the previous frame
    std::vector<double> prev;
    Flicks t = start;
    Flicks lastPts = -1;
    const Flicks step = kFlicksPerSecond / 60; // never skip a frame of <= 60 fps video
    while (t < start + duration) {
        if (cancel && cancel->load())
            return {};
        Flicks pts = -1;
        const QImage img = dec.frameAt(t, QSize(64, 36), &pts);
        if (img.isNull())
            break;
        if (pts != lastPts) {
            const std::vector<double> h = histogram(img);
            if (!prev.empty())
                diffs.push_back({pts, distance(prev, h)});
            prev = h;
            lastPts = pts;
        }
        t += step;
        if (progress)
            progress(double(t - start) / double(std::max<Flicks>(1, duration)));
    }
    if (diffs.isEmpty())
        return cuts;
    // Adaptive threshold: well above the usual frame-to-frame change.
    std::vector<double> sorted;
    for (const auto& d : diffs)
        sorted.push_back(d.second);
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[sorted.size() / 2];
    const double thr = std::max(0.30, median * 4.0);
    const Flicks minShot = time::fromSeconds(minShotSeconds);
    Flicks last = start;
    for (int i = 0; i < diffs.size(); ++i) {
        const auto [pts, d] = diffs[i];
        // A cut is a local peak above the threshold.
        const bool peak = (i == 0 || d >= diffs[i - 1].second) && (i + 1 == diffs.size() || d >= diffs[i + 1].second);
        if (d > thr && peak && pts - last >= minShot && start + duration - pts >= minShot / 2) {
            cuts.push_back(pts);
            last = pts;
        }
    }
    return cuts;
}

std::vector<float> to16kMono(const float* in, std::int64_t frames)
{
    // 31-tap windowed-sinc low-pass at ~7 kHz, then keep every 3rd sample.
    constexpr int kTaps = 31;
    static const std::vector<double> taps = [] {
        std::vector<double> t(kTaps);
        const double fc = 7000.0 / 48000.0;
        double sum = 0;
        for (int i = 0; i < kTaps; ++i) {
            const double n = i - (kTaps - 1) / 2.0;
            const double sinc = n == 0 ? 2 * fc : std::sin(2 * std::numbers::pi * fc * n) / (std::numbers::pi * n);
            const double w = 0.54 - 0.46 * std::cos(2 * std::numbers::pi * i / (kTaps - 1));
            t[size_t(i)] = sinc * w;
            sum += t[size_t(i)];
        }
        for (double& v : t)
            v /= sum;
        return t;
    }();
    std::vector<float> mono(size_t(std::max<std::int64_t>(0, frames)));
    for (std::int64_t i = 0; i < frames; ++i)
        mono[size_t(i)] = 0.5f * (in[2 * i] + in[2 * i + 1]);
    std::vector<float> out;
    out.reserve(size_t(frames / 3 + 1));
    for (std::int64_t i = 0; i < frames; i += 3) {
        double acc = 0;
        for (int k = 0; k < kTaps; ++k) {
            const std::int64_t j = i + k - (kTaps - 1) / 2;
            if (j >= 0 && j < frames)
                acc += taps[size_t(k)] * mono[size_t(j)];
        }
        out.push_back(float(acc));
    }
    return out;
}

std::vector<float> extractSpeechAudio(const QString& path, Flicks start, Flicks duration, const std::atomic<bool>* cancel)
{
    AudioDecoder d;
    if (!d.open(path))
        return {};
    const std::int64_t s0 = flicksToSamples(start), total = flicksToSamples(duration);
    std::vector<float> stereo(size_t(std::max<std::int64_t>(0, total)) * 2);
    const int chunk = 48000 * 10;
    for (std::int64_t done = 0; done < total; done += chunk) {
        if (cancel && cancel->load())
            return {};
        const int n = int(std::min<std::int64_t>(chunk, total - done));
        d.read(s0 + done, n, stereo.data() + 2 * done);
    }
    return to16kMono(stereo.data(), total);
}

} // namespace mf
