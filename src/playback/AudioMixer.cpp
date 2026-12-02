#include "AudioMixer.h"

#include "AudioDecoder.h"
#include "AudioGain.h"

#include "signalsmith-stretch.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mf {

struct AudioMixer::Stretcher {
    signalsmith::stretch::SignalsmithStretch<float> st{42}; // fixed seed: the same sound every time
    std::int64_t nextOut = -1; // timeline sample expected next (-1: start / after a seek)
    double nextIn = 0;         // next source sample to feed
    std::vector<float> in[2], out[2];
};

AudioMixer::AudioMixer() = default;
AudioMixer::~AudioMixer() = default;

AudioDecoder* AudioMixer::decoderFor(const QString& path)
{
    auto it = m_decoders.find(path);
    if (it == m_decoders.end()) {
        if (m_decoders.size() > 16)
            m_decoders.clear();
        auto d = std::make_shared<AudioDecoder>();
        if (!d->open(path))
            d.reset();
        it = m_decoders.insert(path, d);
    }
    return it.value().get();
}

void AudioMixer::mix(const RenderContext& ctx, std::int64_t start, int frames, float* out)
{
    std::fill(out, out + size_t(frames) * kAudioChannels, 0.0f);
    const std::int64_t end = start + frames;
    if (m_tmp.size() < size_t(frames) * kAudioChannels)
        m_tmp.resize(size_t(frames) * kAudioChannels);

    for (const Track& track : ctx.timeline.tracks) {
        if (track.type != TrackType::Audio || track.muted)
            continue;
        // Tracks with their own sound settings are mixed separately first.
        float* const mixOut = out;
        if (track.hasMix()) {
            if (m_trackBuf.size() < size_t(frames) * kAudioChannels)
                m_trackBuf.resize(size_t(frames) * kAudioChannels);
            std::fill(m_trackBuf.begin(), m_trackBuf.begin() + std::ptrdiff_t(frames) * kAudioChannels, 0.0f);
            out = m_trackBuf.data();
        }
        for (const Clip& c : track.clips) {
            const std::int64_t cs = flicksToSamples(c.start);
            const std::int64_t ce = flicksToSamples(c.end());
            if (ce <= start)
                continue;
            if (cs >= end)
                break; // sorted
            if (!c.enabled)
                continue;
            const auto mit = ctx.media.constFind(c.mediaId);
            if (mit == ctx.media.constEnd() || mit->missing)
                continue;
            AudioDecoder* d = decoderFor(mit->path);
            if (!d)
                continue;
            const std::int64_t from = std::max(start, cs);
            const std::int64_t to = std::min(end, ce);
            const int n = int(to - from);
            float* dst = out + size_t(from - start) * kAudioChannels;
            // Volume (keyframed dB) x fades, evaluated every 64 samples and
            // interpolated in between (no zipper noise), then pan.
            float panL = 1.0f, panR = 1.0f;
            audio::panGains(c.props.value(prop::Pan).value, &panL, &panR);
            const bool unity = !c.props.contains(prop::Volume) && !c.props.contains(prop::FadeIn) &&
                               !c.props.contains(prop::FadeOut) && panL == 1.0f && panR == 1.0f;
            if (m_gain.size() < size_t(n))
                m_gain.resize(size_t(n));
            if (!unity) {
                constexpr int kBlock = 64;
                for (int b0 = 0; b0 < n; b0 += kBlock) {
                    const int b1 = std::min(n, b0 + kBlock);
                    const float g0 = float(audio::clipGain(c, samplesToFlicks(from + b0)));
                    const float g1 = float(audio::clipGain(c, samplesToFlicks(from + b1)));
                    for (int i = b0; i < b1; ++i)
                        m_gain[size_t(i)] = g0 + (g1 - g0) * float(i - b0) / float(b1 - b0);
                }
            }
            if (m_clip.size() < size_t(n) * kAudioChannels)
                m_clip.resize(size_t(n) * kAudioChannels);
            auto add = [&](int i, float l, float r) {
                m_clip[size_t(i) * kAudioChannels] = l;
                m_clip[size_t(i) * kAudioChannels + 1] = r;
            };
            // Effects, then volume / fades / pan into the mix.
            auto finishClip = [&] {
                applyEffects(c, from, n);
                for (int i = 0; i < n; ++i) {
                    const float g = unity ? 1.0f : m_gain[size_t(i)];
                    dst[size_t(i) * kAudioChannels] += m_clip[size_t(i) * kAudioChannels] * g * panL;
                    dst[size_t(i) * kAudioChannels + 1] += m_clip[size_t(i) * kAudioChannels + 1] * g * panR;
                }
            };
            if (!c.reversed && std::abs(c.speed - 1.0) < 1e-9 && !c.hasSpeedRamp()) {
                d->read(flicksToSamples(c.sourceIn) + (from - cs), n, m_tmp.data());
                for (int i = 0; i < n; ++i)
                    add(i, m_tmp[size_t(i) * kAudioChannels], m_tmp[size_t(i) * kAudioChannels + 1]);
                finishClip();
                continue;
            }
            // Speed change, pitch kept (default): time-stretch.
            if (!c.reversed && c.value(prop::KeepPitch, samplesToFlicks(from)) >= 0.5) {
                stretchClip(c, d, from, n);
                finishClip();
                continue;
            }
            // Speed change / reverse: read the source span and resample it
            // with linear interpolation (pitch follows speed, like tape).
            // The source position is evaluated every 64 samples (exact for
            // constant speed, smooth for speed ramps) and interpolated.
            if (m_pos.size() < size_t(n))
                m_pos.resize(size_t(n));
            auto srcPos = [&](std::int64_t sample) {
                return double(c.sourceTime(samplesToFlicks(sample))) / 14700.0; // flicks -> 48 kHz samples
            };
            double lo0 = 1e300, hi0 = -1e300;
            constexpr int kBlock = 64;
            for (int b0 = 0; b0 < n; b0 += kBlock) {
                const int b1 = std::min(n, b0 + kBlock);
                const double p0 = srcPos(from + b0), p1 = srcPos(from + b1);
                for (int i = b0; i < b1; ++i)
                    m_pos[size_t(i)] = p0 + (p1 - p0) * double(i - b0) / double(b1 - b0);
                lo0 = std::min({lo0, p0, p1});
                hi0 = std::max({hi0, p0, p1});
            }
            const std::int64_t lo = std::int64_t(std::floor(lo0));
            const int span = int(std::ceil(hi0 - double(lo))) + 3;
            if (m_src.size() < size_t(span) * kAudioChannels)
                m_src.resize(size_t(span) * kAudioChannels);
            d->read(lo, span, m_src.data());
            for (int i = 0; i < n; ++i) {
                const double pos = m_pos[size_t(i)] - double(lo);
                const int k = std::clamp(int(pos), 0, span - 2);
                const float f = float(pos - k);
                float v[2];
                for (int ch = 0; ch < kAudioChannels; ++ch) {
                    const float a = m_src[size_t(k) * kAudioChannels + ch];
                    const float b = m_src[size_t(k + 1) * kAudioChannels + ch];
                    v[ch] = a + (b - a) * f;
                }
                add(i, v[0], v[1]);
            }
            finishClip();
        }
        if (track.hasMix()) {
            out = mixOut;
            applyTrackMix(track, start, frames, m_trackBuf.data());
            for (size_t i = 0; i < size_t(frames) * kAudioChannels; ++i)
                out[i] += m_trackBuf[i];
        }
    }
    for (int i = 0; i < frames * kAudioChannels; ++i)
        out[i] = audio::softLimit(out[i]);
}

namespace {
// RBJ audio-EQ-cookbook biquads at 48 kHz (double precision).
struct Coef {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
};
constexpr double kFs = 48000.0;

Coef highpass(double f, double q = 0.7071)
{
    const double w = 2 * std::numbers::pi * f / kFs, c = std::cos(w), al = std::sin(w) / (2 * q), a0 = 1 + al;
    return {(1 + c) / 2 / a0, -(1 + c) / a0, (1 + c) / 2 / a0, -2 * c / a0, (1 - al) / a0};
}
Coef peaking(double f, double q, double db)
{
    const double A = std::pow(10.0, db / 40), w = 2 * std::numbers::pi * f / kFs, c = std::cos(w), al = std::sin(w) / (2 * q);
    const double a0 = 1 + al / A;
    return {(1 + al * A) / a0, -2 * c / a0, (1 - al * A) / a0, -2 * c / a0, (1 - al / A) / a0};
}
Coef shelf(double f, double db, bool high)
{
    const double A = std::pow(10.0, db / 40), w = 2 * std::numbers::pi * f / kFs, c = std::cos(w), s = std::sin(w);
    const double al = s / 2 * std::sqrt(2.0); // shelf slope S = 1
    const double sq = 2 * std::sqrt(A) * al;
    if (!high) {
        const double a0 = (A + 1) + (A - 1) * c + sq;
        return {A * ((A + 1) - (A - 1) * c + sq) / a0, 2 * A * ((A - 1) - (A + 1) * c) / a0,
                A * ((A + 1) - (A - 1) * c - sq) / a0, -2 * ((A - 1) + (A + 1) * c) / a0,
                ((A + 1) + (A - 1) * c - sq) / a0};
    }
    const double a0 = (A + 1) - (A - 1) * c + sq;
    return {A * ((A + 1) + (A - 1) * c + sq) / a0, -2 * A * ((A - 1) + (A + 1) * c) / a0,
            A * ((A + 1) + (A - 1) * c - sq) / a0, 2 * ((A - 1) - (A + 1) * c) / a0,
            ((A + 1) - (A - 1) * c - sq) / a0};
}
inline double run(const Coef& k, double* z, double x) // transposed direct form II
{
    const double y = k.b0 * x + z[0];
    z[0] = k.b1 * x - k.a1 * y + z[1];
    z[1] = k.b2 * x - k.a2 * y;
    return y;
}
} // namespace

void AudioMixer::applyEffects(const Clip& c, std::int64_t from, int n)
{
    const double lowCut = c.props.value(prop::LowCut).value;
    const double eq[3] = {c.props.value(prop::EqLow).value, c.props.value(prop::EqMid).value,
                          c.props.value(prop::EqHigh).value};
    const double comp = std::clamp(c.props.value(prop::Compressor).value, 0.0, 100.0);
    if (lowCut <= 0 && eq[0] == 0 && eq[1] == 0 && eq[2] == 0 && comp <= 0)
        return; // nothing to do (most clips)
    if (m_dsp.size() > 64)
        m_dsp.clear();
    ClipDsp& st = m_dsp[c.id];
    if (st.next != from)
        st = ClipDsp{}; // seek / first block: start fresh
    st.next = from + n;
    Coef k[4];
    bool on[4] = {lowCut > 0, eq[0] != 0, eq[1] != 0, eq[2] != 0};
    if (on[0]) k[0] = highpass(std::clamp(lowCut, 20.0, 2000.0));
    if (on[1]) k[1] = shelf(120.0, std::clamp(eq[0], -24.0, 24.0), false);
    if (on[2]) k[2] = peaking(1500.0, 0.8, std::clamp(eq[1], -24.0, 24.0));
    if (on[3]) k[3] = shelf(6000.0, std::clamp(eq[2], -24.0, 24.0), true);
    // One-knob compressor: threshold -10..-35 dB, ratio 1..6:1, fast attack,
    // gentle release, automatic make-up gain.
    const double thr = -10.0 - 0.25 * comp, ratio = 1.0 + comp * 0.05;
    const double makeup = -thr * (1.0 - 1.0 / ratio) * 0.35;
    const double att = std::exp(-1.0 / (0.005 * kFs)), rel = std::exp(-1.0 / (0.15 * kFs));
    for (int i = 0; i < n; ++i) {
        double s[2] = {m_clip[size_t(i) * 2], m_clip[size_t(i) * 2 + 1]};
        for (int f = 0; f < 4; ++f)
            if (on[f])
                for (int ch = 0; ch < 2; ++ch)
                    s[ch] = run(k[f], st.z[f][ch], s[ch]);
        if (comp > 0) {
            const double x = std::max(std::abs(s[0]), std::abs(s[1]));
            st.env = x > st.env ? att * st.env + (1 - att) * x : rel * st.env + (1 - rel) * x;
            const double level = st.env > 1e-6 ? 20.0 * std::log10(st.env) : -120.0;
            const double reduce = level > thr ? (level - thr) * (1.0 - 1.0 / ratio) : 0.0;
            const double g = std::pow(10.0, (makeup - reduce) / 20.0);
            s[0] *= g;
            s[1] *= g;
        }
        m_clip[size_t(i) * 2] = float(s[0]);
        m_clip[size_t(i) * 2 + 1] = float(s[1]);
    }
}

void AudioMixer::stretchClip(const Clip& c, AudioDecoder* d, std::int64_t from, int n)
{
    if (m_stretch.size() > 16)
        m_stretch.clear();
    std::shared_ptr<Stretcher>& sp = m_stretch[c.id];
    if (!sp) {
        sp = std::make_shared<Stretcher>();
        sp->st.presetDefault(kAudioChannels, float(kAudioRate));
    }
    Stretcher& s = *sp;
    auto src = [&](std::int64_t sample) { return double(c.sourceTime(samplesToFlicks(sample))) / 14700.0; };
    const double p0 = src(from), p1 = src(from + n);
    const double rate = std::max(0.0, (p1 - p0) / std::max(1, n)); // source samples per output sample
    // The stretcher works ahead of its output by this much input.
    auto lookahead = [&](double r) { return s.st.inputLatency() + r * s.st.outputLatency(); };
    // Source samples [pos, pos + count) as two planar channels.
    auto readInput = [&](double pos, int count) {
        for (auto& ch : s.in)
            ch.assign(size_t(std::max(1, count)), 0.0f);
        if (count <= 0)
            return;
        const std::int64_t start = std::int64_t(std::floor(pos));
        if (m_src.size() < size_t(count) * kAudioChannels)
            m_src.resize(size_t(count) * kAudioChannels);
        if (start >= 0) {
            d->read(start, count, m_src.data());
        } else { // before the file starts: silence, then the file
            std::fill(m_src.begin(), m_src.begin() + std::ptrdiff_t(count) * kAudioChannels, 0.0f);
            const int skip = int(std::min<std::int64_t>(count, -start));
            if (count > skip)
                d->read(0, count - skip, m_src.data() + size_t(skip) * kAudioChannels);
        }
        for (int i = 0; i < count; ++i)
            for (int ch = 0; ch < kAudioChannels; ++ch)
                s.in[ch][size_t(i)] = m_src[size_t(i) * kAudioChannels + ch];
    };
    struct Planar {
        std::vector<float>* ch;
        float* operator[](int c) { return ch[c].data(); }
    };
    if (s.nextOut != from) {
        // Start or seek: prime the stretcher so its output starts exactly at p0.
        const int len = int(std::ceil(lookahead(rate)));
        readInput(p0, len);
        s.st.outputSeek(Planar{s.in}, len);
        s.nextIn = p0 + len;
    }
    // Feed what keeps the stretcher's position on the clip's source time
    // (self-correcting, also for speed ramps).
    const double target = p1 + lookahead(rate);
    const int k = std::max(0, int(std::llround(target - s.nextIn)));
    readInput(s.nextIn, k);
    for (auto& ch : s.out)
        ch.assign(size_t(n), 0.0f);
    s.st.process(Planar{s.in}, k, Planar{s.out}, n);
    s.nextIn += k;
    s.nextOut = from + n;
    for (int i = 0; i < n; ++i) {
        m_clip[size_t(i) * kAudioChannels] = s.out[0][size_t(i)];
        m_clip[size_t(i) * kAudioChannels + 1] = s.out[1][size_t(i)];
    }
}

void AudioMixer::applyTrackMix(const Track& t, std::int64_t start, int frames, float* buf)
{
    // EQ (same filters as the clip EQ), state kept while playback is continuous.
    if (m_trackDsp.size() > 32)
        m_trackDsp.clear();
    ClipDsp& st = m_trackDsp[t.id];
    if (st.next != start)
        st = ClipDsp{};
    st.next = start + frames;
    const bool eq[3] = {t.eqLow != 0, t.eqMid != 0, t.eqHigh != 0};
    Coef k[3];
    if (eq[0]) k[0] = shelf(120.0, std::clamp(t.eqLow, -24.0, 24.0), false);
    if (eq[1]) k[1] = peaking(1500.0, 0.8, std::clamp(t.eqMid, -24.0, 24.0));
    if (eq[2]) k[2] = shelf(6000.0, std::clamp(t.eqHigh, -24.0, 24.0), true);
    const float gain = float(std::pow(10.0, std::clamp(t.volumeDb, -60.0, 12.0) / 20.0));
    float panL = 1.0f, panR = 1.0f;
    audio::panGains(t.pan, &panL, &panR);
    for (int i = 0; i < frames; ++i) {
        double s[2] = {buf[size_t(i) * 2], buf[size_t(i) * 2 + 1]};
        for (int f = 0; f < 3; ++f)
            if (eq[f])
                for (int ch = 0; ch < 2; ++ch)
                    s[ch] = run(k[f], st.z[f][ch], s[ch]);
        buf[size_t(i) * 2] = float(s[0]) * gain * panL;
        buf[size_t(i) * 2 + 1] = float(s[1]) * gain * panR;
    }
}

} // namespace mf
