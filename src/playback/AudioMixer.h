#pragma once
// Mixes all audible audio-track clips for a range of timeline samples
// (48 kHz stereo float). Not thread-safe: owned by one audio thread.

#include "RenderContext.h"

#include <memory>
#include <vector>

namespace mf {

class AudioDecoder;

class AudioMixer {
public:
    AudioMixer();
    ~AudioMixer();

    // out: 2 * frames floats, overwritten.
    void mix(const RenderContext& ctx, std::int64_t startSample, int frames, float* out);
    void releaseResources() { m_decoders.clear(); }

private:
    AudioDecoder* decoderFor(const QString& path);
    QHash<QString, std::shared_ptr<AudioDecoder>> m_decoders; // path -> decoder (nullptr = failed)
    std::vector<float> m_tmp;
    std::vector<float> m_src;
    std::vector<float> m_gain;
};

} // namespace mf
