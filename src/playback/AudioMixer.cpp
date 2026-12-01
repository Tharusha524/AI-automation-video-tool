#include "AudioMixer.h"

#include "AudioDecoder.h"

#include <algorithm>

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
            d->read(flicksToSamples(c.sourceIn) + (from - cs), n, m_tmp.data());
            float* dst = out + size_t(from - start) * kAudioChannels;
            for (int i = 0; i < n * kAudioChannels; ++i)
                dst[i] += m_tmp[size_t(i)];
        }
    }
    for (int i = 0; i < frames * kAudioChannels; ++i)
        out[i] = std::clamp(out[i], -1.0f, 1.0f);
}

} // namespace mf
