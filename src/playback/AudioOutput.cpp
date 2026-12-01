#include "AudioOutput.h"

#include "AudioDecoder.h"

#include <miniaudio.h>

#include <QElapsedTimer>

#include <algorithm>
#include <cstring>

namespace mf {

namespace {
std::int64_t monotonicNs()
{
    static QElapsedTimer t = [] {
        QElapsedTimer e;
        e.start();
        return e;
    }();
    return t.nsecsElapsed();
}
} // namespace

std::int64_t AudioOutput::nowNs()
{
    return monotonicNs();
}

// ------------------------------------------------------------------ ring
AudioRing::AudioRing(int capacityFrames)
    : m_data(size_t(capacityFrames) * kAudioChannels), m_capacity(capacityFrames)
{
}

int AudioRing::available() const { return int(m_written.load(std::memory_order_acquire) - m_read.load(std::memory_order_acquire)); }
int AudioRing::freeSpace() const { return m_capacity - available(); }

int AudioRing::write(const float* frames, int count)
{
    count = std::min(count, freeSpace());
    std::int64_t w = m_written.load(std::memory_order_relaxed);
    for (int i = 0; i < count; ++i, ++w) {
        const size_t slot = size_t(w % m_capacity) * kAudioChannels;
        m_data[slot] = frames[2 * i];
        m_data[slot + 1] = frames[2 * i + 1];
    }
    m_written.store(w, std::memory_order_release);
    return count;
}

int AudioRing::read(float* frames, int count)
{
    count = std::min(count, available());
    std::int64_t r = m_read.load(std::memory_order_relaxed);
    for (int i = 0; i < count; ++i, ++r) {
        const size_t slot = size_t(r % m_capacity) * kAudioChannels;
        frames[2 * i] = m_data[slot];
        frames[2 * i + 1] = m_data[slot + 1];
    }
    m_read.store(r, std::memory_order_release);
    return count;
}

void AudioRing::clear()
{
    m_read.store(m_written.load());
}

// ---------------------------------------------------------------- device
struct AudioOutput::Impl {
    ma_context context{};
    ma_device device{};
    bool contextInit = false;
    bool deviceInit = false;
};

void AudioOutput::callback(void* device, void* out, const void*, unsigned frames)
{
    auto* self = static_cast<AudioOutput*>(static_cast<ma_device*>(device)->pUserData);
    auto* dst = static_cast<float*>(out);
    const int got = self->m_ring ? self->m_ring->read(dst, int(frames)) : 0;
    if (got < int(frames)) {
        std::memset(dst + size_t(got) * kAudioChannels, 0, size_t(int(frames) - got) * kAudioChannels * sizeof(float));
        if (self->m_consumed.load() > 0)
            self->m_underruns.fetch_add(1); // not counted while audio is still starting
    }
    // Only real audio advances the clock: if the mixer falls behind (or is
    // still opening files at start), the picture waits instead of drifting.
    self->m_consumed.fetch_add(got);
    self->m_lastCallbackNs.store(monotonicNs());
}

namespace {
void maCallback(ma_device* device, void* out, const void* in, ma_uint32 frames)
{
    AudioOutput::callback(device, out, in, frames);
}
} // namespace

AudioOutput::AudioOutput() = default;

AudioOutput::~AudioOutput()
{
    stop();
}

bool AudioOutput::isRunning() const
{
    return d && d->deviceInit && ma_device_is_started(&d->device);
}

bool AudioOutput::start(AudioRing* ring, bool useNullDevice, QString* error)
{
    stop();
    m_ring = ring;
    m_consumed = 0;
    m_underruns = 0;
    m_lastCallbackNs = monotonicNs();
    d = std::make_unique<Impl>();

    ma_backend nullBackend[] = {ma_backend_null};
    if (ma_context_init(useNullDevice ? nullBackend : nullptr, useNullDevice ? 1 : 0, nullptr, &d->context) != MA_SUCCESS) {
        if (error) *error = QStringLiteral("No audio system available.");
        d.reset();
        return false;
    }
    d->contextInit = true;

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = kAudioChannels;
    cfg.sampleRate = kAudioRate;
    cfg.periodSizeInMilliseconds = 10;
    cfg.dataCallback = maCallback;
    cfg.pUserData = this;
    if (ma_device_init(&d->context, &cfg, &d->device) != MA_SUCCESS) {
        if (error) *error = QStringLiteral("Cannot open the audio output device.");
        ma_context_uninit(&d->context);
        d.reset();
        return false;
    }
    d->deviceInit = true;
    if (ma_device_start(&d->device) != MA_SUCCESS) {
        if (error) *error = QStringLiteral("Cannot start audio playback.");
        stop();
        return false;
    }
    return true;
}

void AudioOutput::stop()
{
    if (!d)
        return;
    if (d->deviceInit)
        ma_device_uninit(&d->device); // stops and waits for the callback to finish
    if (d->contextInit)
        ma_context_uninit(&d->context);
    d.reset();
}

} // namespace mf
