#include "BeatDetector.h"

#include "AudioDecoder.h"
#include "ThumbnailCache.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace mf {

// ----------------------------------------------------------- BeatInfo
Flicks BeatInfo::beatInterval() const
{
    return bpm > 0 ? time::fromSeconds(60.0 / bpm) : 0;
}

Flicks BeatInfo::beatIntervalAt(Flicks t) const
{
    if (beats.size() < 2)
        return beatInterval();
    auto it = std::upper_bound(beats.begin(), beats.end(), t);
    const qsizetype i = std::clamp<qsizetype>(it - beats.begin(), 1, beats.size() - 1);
    return beats[i] - beats[i - 1];
}

bool BeatInfo::variableTempo() const { return bpm > 0 && (maxBpm - minBpm) / bpm > 0.06; }

void BeatInfo::setBeatsPerBar(int n, Flicks barStart)
{
    beatsPerBar = std::clamp(n, 1, 12);
    downbeats.clear();
    if (beats.isEmpty())
        return;
    // Bars start on the beat nearest to barStart (or on the first beat).
    qsizetype first = 0;
    if (barStart >= 0)
        first = std::lower_bound(beats.begin(), beats.end(), nearestBeat(barStart)) - beats.begin();
    first %= beatsPerBar;
    for (qsizetype i = first; i < beats.size(); i += beatsPerBar)
        downbeats.push_back(beats[i]);
    edited = true;
}

void BeatInfo::shiftTo(Flicks beatTime, Flicks newTime)
{
    if (beats.isEmpty())
        return;
    const Flicks d = newTime - nearestBeat(beatTime);
    for (Flicks& b : beats)
        b = std::max<Flicks>(0, b + d);
    for (Flicks& b : downbeats)
        b = std::max<Flicks>(0, b + d);
    edited = true;
}

void BeatInfo::addBeat(Flicks t)
{
    auto it = std::lower_bound(beats.begin(), beats.end(), t);
    if (it != beats.end() && *it == t)
        return;
    beats.insert(it, t);
    edited = true;
}

bool BeatInfo::removeBeat(Flicks t, Flicks tolerance)
{
    if (beats.isEmpty())
        return false;
    const Flicks b = nearestBeat(t);
    if (std::abs(b - t) > tolerance)
        return false;
    beats.removeOne(b);
    downbeats.removeOne(b);
    edited = true;
    return true;
}

Flicks BeatInfo::nextBeat(Flicks t) const
{
    auto it = std::lower_bound(beats.begin(), beats.end(), t);
    return it == beats.end() ? t : *it;
}

Flicks BeatInfo::nearestBeat(Flicks t) const
{
    if (beats.isEmpty())
        return t;
    auto it = std::lower_bound(beats.begin(), beats.end(), t);
    if (it == beats.end())
        return beats.last();
    if (it == beats.begin())
        return *it;
    return (*it - t) < (t - *(it - 1)) ? *it : *(it - 1);
}

QJsonObject BeatInfo::toJson() const
{
    QJsonArray b, d;
    for (Flicks t : beats)
        b.append(QString::number(t));
    for (Flicks t : downbeats)
        d.append(QString::number(t));
    return {{"version", 2}, {"bpm", bpm}, {"minBpm", minBpm}, {"maxBpm", maxBpm}, {"beatsPerBar", beatsPerBar},
            {"edited", edited}, {"confidence", confidence}, {"duration", QString::number(duration)},
            {"beats", b}, {"downbeats", d}};
}

BeatInfo BeatInfo::fromJson(const QJsonObject& o)
{
    BeatInfo i;
    // Version 1 files (steady tempo, 4/4 assumed) are analysed again.
    if (o.value("version").toInt() != 2)
        return i;
    i.bpm = o.value("bpm").toDouble();
    i.minBpm = o.value("minBpm").toDouble(i.bpm);
    i.maxBpm = o.value("maxBpm").toDouble(i.bpm);
    i.beatsPerBar = o.value("beatsPerBar").toInt(4);
    i.edited = o.value("edited").toBool();
    i.confidence = o.value("confidence").toDouble();
    i.duration = o.value("duration").toString().toLongLong();
    for (const QJsonValue& v : o.value("beats").toArray())
        i.beats.push_back(v.toString().toLongLong());
    for (const QJsonValue& v : o.value("downbeats").toArray())
        i.downbeats.push_back(v.toString().toLongLong());
    return i;
}

// ---------------------------------------------------------------- FFT
void fft(std::vector<std::complex<float>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) { // bit reversal
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * std::numbers::pi / double(len);
        const std::complex<float> wl(float(std::cos(ang)), float(std::sin(ang)));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (size_t k = 0; k < len / 2; ++k) {
                const std::complex<float> u = a[i + k];
                const std::complex<float> v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

// --------------------------------------------------------- detection
BeatInfo detectBeatsFromSamples(const std::vector<float>& mono, int rate)
{
    BeatInfo info;
    info.duration = time::fromSeconds(double(mono.size()) / rate);
    constexpr int kFrame = 1024;
    constexpr int kHop = 128;
    if (int(mono.size()) < kFrame * 4)
        return info;
    const double fps = double(rate) / kHop; // onset envelope rate

    // Hann window
    std::vector<float> window(kFrame);
    for (int i = 0; i < kFrame; ++i)
        window[size_t(i)] = float(0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / (kFrame - 1)));

    // 1. Spectral flux on log magnitudes
    const int bins = kFrame / 2;
    const int maxBin = std::min(bins, int(6000.0 * kFrame / rate)); // up to 6 kHz
    std::vector<float> prev(size_t(bins), 0.0f), env, lowEnv;
    const int lowBin = std::max(2, int(200.0 * kFrame / rate)); // below 200 Hz: kick and bass
    std::vector<std::complex<float>> buf(kFrame);
    for (size_t pos = 0; pos + kFrame <= mono.size(); pos += kHop) {
        for (int i = 0; i < kFrame; ++i)
            buf[size_t(i)] = {mono[pos + size_t(i)] * window[size_t(i)], 0.0f};
        fft(buf);
        float flux = 0, low = 0;
        for (int b = 1; b < maxBin; ++b) {
            const float lin = std::abs(buf[size_t(b)]);
            const float mag = std::log1p(1000.0f * lin);
            flux += std::max(0.0f, mag - prev[size_t(b)]);
            prev[size_t(b)] = mag;
            if (b < lowBin)
                low += lin; // bass energy (linear: a kick stands out from a click)
        }
        env.push_back(flux);
        lowEnv.push_back(low);
    }
    // Remove the slowly varying part (local mean over ~0.5 s), keep peaks.
    const int half = int(fps * 0.25);
    std::vector<float> onset(env.size());
    {
        std::vector<double> prefix(env.size() + 1, 0.0);
        for (size_t i = 0; i < env.size(); ++i)
            prefix[i + 1] = prefix[i] + env[i];
        for (size_t i = 0; i < env.size(); ++i) {
            const size_t a = i >= size_t(half) ? i - size_t(half) : 0;
            const size_t b = std::min(env.size(), i + size_t(half) + 1);
            const double mean = (prefix[b] - prefix[a]) / double(b - a);
            onset[i] = float(std::max(0.0, env[i] - mean));
        }
    }
    // Bass accents: rise of the low-band energy.
    std::vector<float> lowOnset(lowEnv.size());
    for (size_t i = 0; i < lowEnv.size(); ++i)
        lowOnset[i] = std::max(0.0f, lowEnv[i] - (i >= 2 ? lowEnv[i - 2] : 0.0f));
    const double energy = std::accumulate(onset.begin(), onset.end(), 0.0);
    if (energy <= 1e-3 * double(onset.size()))
        return info; // silence / no rhythm

    // 2. Tempo, also when it changes: autocorrelation in 6 s windows (1 s
    //    apart), then the smoothest path through the windows' tempo choices
    //    (Viterbi), with a soft preference for ~120 BPM against half/double
    //    tempo mistakes.
    const int minLag = int(std::floor(fps * 60.0 / 200.0));
    const int maxLag = int(std::ceil(fps * 60.0 / 60.0));
    auto autocorr = [&](size_t from, size_t to, std::vector<double>& ac) {
        ac.assign(size_t(maxLag + 2), 0.0);
        for (int lag = minLag; lag <= maxLag + 1; ++lag) {
            double s = 0;
            for (size_t i = from + size_t(lag); i < to; ++i)
                s += double(onset[i]) * onset[i - size_t(lag)];
            ac[size_t(lag)] = s / double(std::max<size_t>(1, to - from - std::min(to - from, size_t(lag))));
        }
    };
    auto prior = [&](int lag) {
        const double bpm = 60.0 * fps / lag;
        return std::exp(-0.5 * std::pow(std::log2(bpm / 120.0) / 0.9, 2));
    };
    std::vector<double> acAll;
    autocorr(0, onset.size(), acAll);
    const size_t winLen = size_t(fps * 6.0), winHop = size_t(fps * 1.0);
    std::vector<size_t> winCentre;
    std::vector<std::vector<double>> acWin; // per window, normalised autocorrelation
    if (onset.size() <= winLen + winHop) {
        winCentre.push_back(onset.size() / 2);
        acWin.push_back(acAll);
    } else {
        std::vector<double> ac;
        for (size_t a = 0; a + winLen <= onset.size(); a += winHop) {
            autocorr(a, a + winLen, ac);
            acWin.push_back(ac);
            winCentre.push_back(a + winLen / 2);
        }
    }
    const size_t W = acWin.size();
    std::vector<std::vector<double>> emis(W, std::vector<double>(size_t(maxLag + 2), -1e9));
    for (size_t w = 0; w < W; ++w) {
        const std::vector<double>& ac = acWin[w];
        const double top = *std::max_element(ac.begin() + minLag, ac.begin() + maxLag + 1);
        for (int lag = minLag; lag <= maxLag; ++lag)
            emis[w][size_t(lag)] = (top > 1e-12 ? std::log(1e-6 + std::max(0.0, ac[size_t(lag)]) / top) : 0.0) +
                                   std::log(prior(lag));
    }
    // Viterbi: tempo changes cost (log tempo ratio)^2, so gradual changes and
    // real jumps are followed but window-to-window noise is not.
    std::vector<std::vector<double>> vs(W, std::vector<double>(size_t(maxLag + 1), -1e18));
    std::vector<std::vector<int>> vb(W, std::vector<int>(size_t(maxLag + 1), -1));
    for (int lag = minLag; lag <= maxLag; ++lag)
        vs[0][size_t(lag)] = emis[0][size_t(lag)];
    constexpr double kChange = 60.0;
    for (size_t w = 1; w < W; ++w) {
        // Best previous state overall (for a jump to a new section's tempo).
        int prevBest = minLag;
        for (int pl = minLag; pl <= maxLag; ++pl)
            if (vs[w - 1][size_t(pl)] > vs[w - 1][size_t(prevBest)])
                prevBest = pl;
        for (int lag = minLag; lag <= maxLag; ++lag) {
            double best = vs[w - 1][size_t(prevBest)] - 6.0;
            int arg = prevBest;
            for (int pl = std::max(minLag, int(lag * 0.8)); pl <= std::min(maxLag, int(lag * 1.25) + 1); ++pl) {
                const double r = std::log(double(lag) / pl);
                const double v = vs[w - 1][size_t(pl)] - kChange * r * r;
                if (v > best) {
                    best = v;
                    arg = pl;
                }
            }
            vs[w][size_t(lag)] = best + emis[w][size_t(lag)];
            vb[w][size_t(lag)] = arg;
        }
    }
    std::vector<int> lagPath(W, minLag);
    for (int lag = minLag; lag <= maxLag; ++lag)
        if (vs[W - 1][size_t(lag)] > vs[W - 1][size_t(lagPath[W - 1])])
            lagPath[W - 1] = lag;
    for (size_t w = W - 1; w > 0; --w)
        lagPath[w - 1] = vb[w][size_t(lagPath[w])];
    // Refine each window's lag (parabola on its autocorrelation peak) and
    // spread to every frame (linear between window centres).
    std::vector<double> winPeriod(W);
    for (size_t w = 0; w < W; ++w) {
        const int L = lagPath[w];
        double lagR = L;
        const std::vector<double>& ac = acWin[w];
        if (L > minLag && L < maxLag) {
            const double y0 = ac[size_t(L - 1)], y1 = ac[size_t(L)], y2 = ac[size_t(L + 1)];
            const double d = y0 - 2 * y1 + y2;
            if (std::abs(d) > 1e-12)
                lagR += std::clamp(0.5 * (y0 - y2) / d, -0.5, 0.5);
        }
        winPeriod[w] = lagR;
    }
    std::vector<double> period(onset.size());
    for (size_t t = 0; t < onset.size(); ++t) {
        if (t <= winCentre.front()) {
            period[t] = winPeriod.front();
        } else if (t >= winCentre.back()) {
            period[t] = winPeriod.back();
        } else {
            const size_t w = size_t(std::upper_bound(winCentre.begin(), winCentre.end(), t) - winCentre.begin());
            const double f = double(t - winCentre[w - 1]) / double(winCentre[w] - winCentre[w - 1]);
            period[t] = winPeriod[w - 1] + (winPeriod[w] - winPeriod[w - 1]) * f;
        }
    }
    {
        std::vector<double> sorted = winPeriod;
        std::sort(sorted.begin(), sorted.end());
        info.bpm = 60.0 * fps / sorted[sorted.size() / 2];
        info.minBpm = 60.0 * fps / sorted.back();
        info.maxBpm = 60.0 * fps / sorted.front();
    }
    // Confidence: how much the chosen tempo stands out, per window.
    {
        double c = 0;
        for (size_t w = 0; w < W; ++w) {
            const std::vector<double>& ac = acWin[w];
            double mean = 0, peak = 0;
            for (int lag = minLag; lag <= maxLag; ++lag)
                mean += ac[size_t(lag)];
            mean /= (maxLag - minLag + 1);
            for (int l = std::max(minLag, lagPath[w] - 1); l <= std::min(maxLag, lagPath[w] + 1); ++l)
                peak = std::max(peak, ac[size_t(l)]);
            c += std::clamp(1.0 - mean / std::max(1e-12, peak), 0.0, 1.0);
        }
        info.confidence = c / double(W);
    }

    // 3. Dynamic-programming beat tracking (Ellis 2007) with the local period.
    const double tightness = 100.0;
    const size_t n = onset.size();
    std::vector<double> score(n, 0.0);
    std::vector<int> back(n, -1);
    for (size_t t = 0; t < n; ++t) {
        const double per = period[t];
        double best = 0;
        int arg = -1;
        const int lo = int(t) - int(std::round(2 * per));
        const int hi = int(t) - int(std::round(per / 2));
        for (int p = std::max(0, lo); p <= hi; ++p) {
            const double r = std::log(double(int(t) - p) / per);
            const double s = score[size_t(p)] - tightness * r * r;
            if (arg < 0 || s > best) {
                best = s;
                arg = p;
            }
        }
        score[t] = onset[t] + (arg >= 0 ? best : 0.0);
        back[t] = arg;
    }
    const double lastPeriod = period.back();
    // Start from the best score within the last beat period.
    size_t end = n - 1;
    for (size_t t = n - std::min(n, size_t(lastPeriod)); t < n; ++t)
        if (score[t] > score[end])
            end = t;
    std::vector<int> path;
    for (int t = int(end); t >= 0; t = back[size_t(t)])
        path.push_back(t);
    std::reverse(path.begin(), path.end());
    // Frame -> time, then refine each beat to the actual attack: within
    // +-60 ms, the sharpest rise of short-term energy (1 ms resolution).
    // (A spectral frame is 85 ms long, so its centre is only approximate.)
    const int step = std::max(1, rate / 1000);   // 1 ms
    const int win = std::max(2, rate / 500);     // 2 ms energy window
    std::vector<float> logE(mono.size() / size_t(step) + 1, 0.0f);
    for (size_t k = 0; k < logE.size(); ++k) {
        const size_t a = k * size_t(step);
        double e = 0;
        for (size_t i = a; i < std::min(mono.size(), a + size_t(win)); ++i)
            e += double(mono[i]) * mono[i];
        logE[k] = float(std::log10(1e-9 + e));
    }
    for (int f : path) {
        const double approx = (f * double(kHop) + kFrame / 2.0) / rate;
        const int centre = int(approx * 1000.0);
        int best = centre;
        float bestRise = 0.0f;
        for (int k = std::max(5, centre - 60); k <= std::min(int(logE.size()) - 1, centre + 60); ++k) {
            const float rise = logE[size_t(k)] - logE[size_t(k - 5)]; // over 5 ms
            if (rise > bestRise) {
                bestRise = rise;
                best = k;
            }
        }
        // Use it only if there is a clear attack (energy up ~2x or more).
        const double t = bestRise > 0.3f ? (best - 3) / 1000.0 : approx;
        info.beats.push_back(time::fromSeconds(std::max(0.0, t)));
    }

    // 4. Bars: which beats carry the accents (low-frequency onsets: kick,
    //    bass) decides beats per bar (2, 3, 4 or 6) and where bars start.
    //    4 is the most common, so other metres must be clearly better.
    std::vector<double> accent(path.size());
    for (size_t i = 0; i < path.size(); ++i) {
        const size_t f = size_t(path[i]);
        double a = 0;
        for (size_t k = f >= 2 ? f - 2 : 0; k <= std::min(lowOnset.size() - 1, f + 2); ++k)
            a = std::max(a, double(lowOnset[k]));
        accent[i] = a;
    }
    // Normalise so the bass accent and the overall onset count alike.
    {
        double ma = 1e-9, mo = 1e-9;
        for (size_t i = 0; i < path.size(); ++i) {
            ma = std::max(ma, accent[i]);
            mo = std::max(mo, double(onset[size_t(path[i])]));
        }
        for (size_t i = 0; i < path.size(); ++i)
            accent[i] = accent[i] / ma + 0.3 * onset[size_t(path[i])] / mo;
    }
    int bestMetre = 4, bestPhase = 0;
    double bestContrast = -1;
    for (int m : {4, 3, 2, 6}) {
        if (int(path.size()) < 2 * m)
            continue;
        for (int ph = 0; ph < m; ++ph) {
            double on = 0, off = 0;
            int non = 0, noff = 0;
            for (size_t i = 0; i < path.size(); ++i)
                if (int(i % size_t(m)) == ph) {
                    on += accent[i];
                    ++non;
                } else {
                    off += accent[i];
                    ++noff;
                }
            const double contrast = (non ? on / non : 0) / std::max(1e-9, noff ? off / noff : 0);
            const double bias = m == 4 ? 1.0 : m == 3 ? 0.93 : 0.88; // 4 unless another is clearly better
            if (contrast * bias > bestContrast) {
                bestContrast = contrast * bias;
                bestMetre = m;
                bestPhase = ph;
            }
        }
    }
    info.beatsPerBar = bestMetre;
    for (size_t i = size_t(bestPhase); i < path.size(); i += size_t(bestMetre))
        info.downbeats.push_back(info.beats[qsizetype(i)]);
    return info;
}

BeatInfo detectBeats(const QString& path, const std::atomic<bool>* cancel)
{
    AudioDecoder dec;
    if (!dec.open(path))
        return {};
    // Decode to mono 12 kHz (48 kHz averaged in groups of 4).
    std::vector<float> mono;
    const int64_t total = flicksToSamples(dec.duration());
    mono.reserve(size_t(std::max<int64_t>(0, total / 4)));
    constexpr int chunk = 48000;
    std::vector<float> buf(size_t(chunk) * kAudioChannels);
    const int64_t limit = total > 0 ? total : int64_t(kAudioRate) * 60 * 20; // unknown length: cap 20 min
    for (int64_t pos = 0; pos < limit; pos += chunk) {
        if (cancel && cancel->load())
            return {};
        dec.read(pos, chunk, buf.data());
        for (int i = 0; i + 3 < chunk; i += 4) {
            float s = 0;
            for (int k = 0; k < 4; ++k)
                s += buf[size_t(i + k) * 2] + buf[size_t(i + k) * 2 + 1];
            mono.push_back(s / 8.0f);
        }
    }
    if (total > 0 && mono.size() > size_t(total / 4))
        mono.resize(size_t(total / 4));
    BeatInfo info = detectBeatsFromSamples(mono, kAudioRate / 4);
    if (total > 0)
        info.duration = dec.duration();
    return info;
}

// -------------------------------------------------------------- cache
BeatCache::BeatCache(const QString& cacheDir) : m_dir(QDir(cacheDir).filePath(QStringLiteral("beats")))
{
    QDir().mkpath(m_dir);
}

QString BeatCache::filePathFor(const MediaItem& item) const
{
    return QDir(m_dir).filePath(ThumbnailCache::keyFor(item) + QStringLiteral(".json"));
}

bool BeatCache::cached(const MediaItem& item, BeatInfo* out) const
{
    QFile f(filePathFor(item));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const BeatInfo i = BeatInfo::fromJson(QJsonDocument::fromJson(f.readAll()).object());
    if (i.duration <= 0)
        return false;
    *out = i;
    return true;
}

bool BeatCache::store(const MediaItem& item, const BeatInfo& info)
{
    QSaveFile f(filePathFor(item));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(info.toJson()).toJson(QJsonDocument::Compact));
    return f.commit();
}

BeatInfo BeatCache::get(const MediaItem& item, const std::atomic<bool>* cancel)
{
    BeatInfo i;
    if (cached(item, &i))
        return i;
    i = detectBeats(item.path, cancel);
    if (i.duration > 0)
        store(item, i);
    return i;
}

} // namespace mf
