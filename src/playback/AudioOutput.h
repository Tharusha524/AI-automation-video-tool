#pragma once
// Audio playback device (miniaudio / WASAPI, 48 kHz stereo float).
//
// The real-time callback never decodes: it only copies from a lock-free
// single-producer/single-consumer ring buffer that the engine's audio thread
// keeps filled. An empty buffer plays silence instead of blocking.

#include <QString>

#include <atomic>
#include <memory>
#include <vector>

namespace mf {

class AudioRing {
public:
    explicit AudioRing(int capacityFrames = 48000 / 2);
    int capacity() const { return m_capacity; }
    int available() const;   // frames ready to read
    int freeSpace() const;   // frames that can be written
    int write(const float* frames, int count);   // producer
    int read(float* frames, int count);          // consumer
    void clear();                                // only while consumer is idle

private:
    std::vector<float> m_data;
    int m_capacity;
    std::atomic<std::int64_t> m_written{0};
    std::atomic<std::int64_t> m_read{0};
};

class AudioOutput {
public:
    AudioOutput();
    ~AudioOutput();

    // useNullDevice: consumes audio in real time without a sound card (tests).
    bool start(AudioRing* ring, bool useNullDevice, QString* error = nullptr);
    void stop();
    bool isRunning() const;

    // Audio frames played since start() (silence from underruns is not
    // counted) and the time of the last callback, for a smooth audio clock.
    std::int64_t framesConsumed() const { return m_consumed.load(); }
    std::int64_t lastCallbackNs() const { return m_lastCallbackNs.load(); }
    int underruns() const { return m_underruns.load(); }

    static void callback(void* device, void* out, const void* in, unsigned frames);
    static std::int64_t nowNs(); // same monotonic clock as lastCallbackNs()

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    std::atomic<std::int64_t> m_consumed{0};
    std::atomic<std::int64_t> m_lastCallbackNs{0};
    std::atomic<int> m_underruns{0};
    AudioRing* m_ring = nullptr;
};

} // namespace mf
