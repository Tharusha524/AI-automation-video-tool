#include "AudioMixer.h"

#include "AudioDecoder.h"
#include "AudioGain.h"

#include <algorithm>
#include <cmath>

namespace mf {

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
            auto add = [&](int i, float l, float r) {
                const float g = unity ? 1.0f : m_gain[size_t(i)];
                dst[size_t(i) * kAudioChannels] += l * g * panL;
                dst[size_t(i) * kAudioChannels + 1] += r * g * panR;
            };
            if (!c.reversed && std::abs(c.speed - 1.0) < 1e-9) {
                d->read(flicksToSamples(c.sourceIn) + (from - cs), n, m_tmp.data());
                for (int i = 0; i < n; ++i)
                    add(i, m_tmp[size_t(i) * kAudioChannels], m_tmp[size_t(i) * kAudioChannels + 1]);
                continue;
            }
            // Speed change / reverse: read the source span and resample it
            // with linear interpolation (pitch follows speed, like tape).
            const double rate = c.reversed ? -c.speed : c.speed;
            const double s0 = double(flicksToSamples(c.sourceTime(samplesToFlicks(from))));
            const double s1 = s0 + rate * (n - 1);
            const std::int64_t lo = std::int64_t(std::floor(std::min(s0, s1)));
            const int span = int(std::ceil(std::abs(s1 - s0))) + 3;
            if (m_src.size() < size_t(span) * kAudioChannels)
                m_src.resize(size_t(span) * kAudioChannels);
            d->read(lo, span, m_src.data());
            for (int i = 0; i < n; ++i) {
                const double pos = s0 + rate * i - double(lo);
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
        }
    }
    for (int i = 0; i < frames * kAudioChannels; ++i)
        out[i] = audio::softLimit(out[i]);
}

} // namespace mf
