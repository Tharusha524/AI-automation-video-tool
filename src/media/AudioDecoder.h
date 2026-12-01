#pragma once
// Audio decoder that delivers 48 kHz stereo float samples (interleaved) for
// any source format, addressed by sample position. Sequential reads decode
// forward; jumps seek. Not thread-safe: one decoder per thread.

#include "Flicks.h"

#include <QString>

#include <memory>
#include <vector>

namespace mf {

inline constexpr int kAudioRate = 48000;
inline constexpr int kAudioChannels = 2;

inline std::int64_t flicksToSamples(Flicks t)
{
    // 705,600,000 / 48,000 = 14,700 flicks per sample (exact).
    return t >= 0 ? t / 14700 : -((-t + 14699) / 14700);
}
inline Flicks samplesToFlicks(std::int64_t s) { return s * 14700; }

class AudioDecoder {
public:
    AudioDecoder();
    ~AudioDecoder();
    AudioDecoder(const AudioDecoder&) = delete;
    AudioDecoder& operator=(const AudioDecoder&) = delete;

    bool open(const QString& path, QString* error = nullptr);
    bool isOpen() const;
    Flicks duration() const;

    // Writes `frames` stereo frames starting at source sample `startSample`
    // into out (2 * frames floats). Silence where the media has no data.
    void read(std::int64_t startSample, int frames, float* out);

    int seekCount() const { return m_seeks; }

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    int m_seeks = 0;
};

} // namespace mf
