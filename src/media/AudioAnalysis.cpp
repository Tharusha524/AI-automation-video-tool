#include "AudioAnalysis.h"

#include "AudioDecoder.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace mf {

namespace {

constexpr int kRate = 48000;
constexpr int kFrame = kRate / 20; // 50 ms analysis frames

// ITU-R BS.1770-4 K-weighting at 48 kHz: high shelf + high-pass (RLB).
struct Biquad {
    double b0, b1, b2, a1, a2;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    double run(double x)
    {
        const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};

struct KWeighting {
    Biquad shelf{1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585};
    Biquad highpass{1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621};
    double run(double x) { return highpass.run(shelf.run(x)); }
};

// Streams samples into 50 ms frames of K-weighted energy per channel.
class Analyzer {
public:
    void feed(const float* in, std::int64_t frames)
    {
        for (std::int64_t i = 0; i < frames; ++i) {
            const double l = in[2 * i], r = in[2 * i + 1];
            m_peak = std::max({m_peak, std::abs(l), std::abs(r)});
            const double kl = m_k[0].run(l), kr = m_k[1].run(r);
            m_acc[0] += kl * kl;
            m_acc[1] += kr * kr;
            if (++m_n == kFrame) {
                energy.push_back(m_acc[0] + m_acc[1]); // sum of channel energies (BS.1770 weights 1.0)
                m_acc[0] = m_acc[1] = 0;
                m_n = 0;
            }
        }
    }
    double peak() const { return m_peak; }
    std::vector<double> energy; // per frame: sum over channels of sum of squares

private:
    KWeighting m_k[2];
    double m_acc[2] = {0, 0};
    int m_n = 0;
    double m_peak = 0;
};

LoudnessResult loudnessFrom(const Analyzer& a)
{
    LoudnessResult r;
    r.peakDb = a.peak() > 1e-9 ? 20.0 * std::log10(a.peak()) : -120.0;
    // 400 ms blocks (8 frames) every 100 ms (2 frames): 75 % overlap.
    std::vector<double> blocks; // mean square summed over channels
    for (size_t i = 0; i + 8 <= a.energy.size(); i += 2) {
        double e = 0;
        for (size_t j = i; j < i + 8; ++j)
            e += a.energy[j];
        blocks.push_back(e / (8.0 * kFrame));
    }
    auto lufs = [](double z) { return z > 0 ? -0.691 + 10.0 * std::log10(z) : -200.0; };
    double sum = 0;
    int n = 0;
    for (double z : blocks)
        if (lufs(z) > -70.0) {
            sum += z;
            ++n;
        }
    if (n == 0)
        return r;
    const double relative = lufs(sum / n) - 10.0;
    double s2 = 0;
    int n2 = 0;
    for (double z : blocks)
        if (lufs(z) > -70.0 && lufs(z) > relative) {
            s2 += z;
            ++n2;
        }
    if (n2 == 0)
        return r;
    r.ok = true;
    r.lufs = lufs(s2 / n2);
    return r;
}

QVector<std::pair<Flicks, Flicks>> speechFrom(const Analyzer& a, Flicks offset)
{
    QVector<std::pair<Flicks, Flicks>> out;
    const size_t n = a.energy.size();
    if (n == 0)
        return out;
    std::vector<double> db(n);
    for (size_t i = 0; i < n; ++i) {
        const double ms = a.energy[i] / (2.0 * kFrame);
        db[i] = ms > 1e-12 ? 10.0 * std::log10(ms) : -120.0;
    }
    // Threshold relative to the loud parts (works for quiet and loud
    // recordings), never below -45 dB.
    std::vector<double> sorted = db;
    std::sort(sorted.begin(), sorted.end());
    const double p90 = sorted[std::min(n - 1, size_t(0.9 * double(n)))];
    const double thr = std::max(-45.0, p90 - 20.0);
    std::vector<bool> on(n);
    for (size_t i = 0; i < n; ++i)
        on[i] = db[i] > thr;
    // Hang-over 250 ms (5 frames), then build ranges; join gaps < 400 ms,
    // drop blips < 150 ms.
    for (size_t i = 0; i < n; ++i)
        if (db[i] > thr)
            for (size_t j = i + 1; j < std::min(n, i + 6); ++j)
                on[j] = true;
    const Flicks fd = kFlicksPerSecond / 20;
    for (size_t i = 0; i < n;) {
        if (!on[i]) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j < n && on[j])
            ++j;
        const Flicks s = offset + Flicks(i) * fd, e = offset + Flicks(j) * fd;
        if (!out.isEmpty() && s - out.back().second < kFlicksPerSecond * 2 / 5)
            out.back().second = e;
        else
            out.push_back({s, e});
        i = j;
    }
    out.erase(std::remove_if(out.begin(), out.end(),
                             [](const auto& r) { return r.second - r.first < kFlicksPerSecond * 3 / 20; }),
              out.end());
    return out;
}

template <class Fn>
bool readFile(const QString& path, Flicks start, Flicks duration, const std::atomic<bool>* cancel, Fn&& feed)
{
    AudioDecoder d;
    if (!d.open(path))
        return false;
    const std::int64_t s0 = flicksToSamples(start);
    const std::int64_t total = flicksToSamples(duration);
    std::vector<float> buf(size_t(kRate) * 2);
    for (std::int64_t done = 0; done < total; done += kRate) {
        if (cancel && cancel->load())
            return false;
        const int n = int(std::min<std::int64_t>(kRate, total - done));
        d.read(s0 + done, n, buf.data());
        feed(buf.data(), n);
    }
    return true;
}

} // namespace

LoudnessResult measureLoudness(const float* interleaved, std::int64_t frames)
{
    Analyzer a;
    a.feed(interleaved, frames);
    return loudnessFrom(a);
}

LoudnessResult measureFileLoudness(const QString& path, Flicks start, Flicks duration, const std::atomic<bool>* cancel)
{
    Analyzer a;
    if (!readFile(path, start, duration, cancel, [&](const float* p, int n) { a.feed(p, n); }))
        return {};
    return loudnessFrom(a);
}

QVector<std::pair<Flicks, Flicks>> detectSpeechInSamples(const float* interleaved, std::int64_t frames)
{
    Analyzer a;
    a.feed(interleaved, frames);
    return speechFrom(a, 0);
}

QVector<std::pair<Flicks, Flicks>> detectSpeech(const QString& path, Flicks start, Flicks duration,
                                                const std::atomic<bool>* cancel)
{
    Analyzer a;
    if (!readFile(path, start, duration, cancel, [&](const float* p, int n) { a.feed(p, n); }))
        return {};
    return speechFrom(a, start);
}

double normalizationGainDb(const LoudnessResult& m, double targetLufs)
{
    if (!m.ok)
        return 0.0;
    double g = targetLufs - m.lufs;
    g = std::min(g, -1.0 - m.peakDb); // keep the peak at or below -1 dBFS
    return std::clamp(g, -30.0, 20.0);
}

} // namespace mf
