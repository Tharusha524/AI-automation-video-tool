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

    // Filter / compressor state of one clip (continues across calls while
    // playback is continuous; reset after a seek).
    struct ClipDsp {
        double z[5][2][2] = {}; // biquad state [filter][channel][2]
        double env = 0;          // compressor envelope
        std::int64_t next = -1;  // sample expected next
    };

private:
    AudioDecoder* decoderFor(const QString& path);
    void applyEffects(const Clip& c, std::int64_t from, int n);
    QHash<QString, std::shared_ptr<AudioDecoder>> m_decoders; // path -> decoder (nullptr = failed)
    std::vector<float> m_tmp;
    std::vector<float> m_src;
    std::vector<float> m_gain;
    std::vector<double> m_pos;
    std::vector<float> m_clip; // one clip's own sound, before effects and volume
    QHash<QString, ClipDsp> m_dsp;
};

} // namespace mf
