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

    struct Stretcher; // time-stretch state of one clip (speed without pitch change)

private:
    AudioDecoder* decoderFor(const QString& path);
    void applyEffects(const Clip& c, std::int64_t from, int n);
    // Fills m_clip with n samples of the clip at timeline sample `from`,
    // time-stretched so the pitch stays (speed != 1 / ramps).
    void stretchClip(const Clip& c, AudioDecoder* d, std::int64_t from, int n);
    // The track's own EQ, volume and pan on its mixed sound (buf: frames stereo).
    void applyTrackMix(const Track& t, std::int64_t start, int frames, float* buf);
    QHash<QString, std::shared_ptr<AudioDecoder>> m_decoders; // path -> decoder (nullptr = failed)
    std::vector<float> m_tmp;
    std::vector<float> m_src;
    std::vector<float> m_gain;
    std::vector<double> m_pos;
    std::vector<float> m_clip; // one clip's own sound, before effects and volume
    QHash<QString, ClipDsp> m_dsp;
    QHash<QString, std::shared_ptr<Stretcher>> m_stretch;
    std::vector<float> m_trackBuf;
    QHash<QString, ClipDsp> m_trackDsp;
};

} // namespace mf
