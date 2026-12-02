#pragma once
// Real-time timeline playback.
//
//  - Render thread: composites frames ahead of the playhead into a small
//    queue (and a frame cache bounded by the performance profile). While
//    paused it renders only the most recent seek request (scrubbing stays
//    responsive because intermediate requests are skipped).
//  - Audio thread: mixes audio ahead into a ring buffer; the device callback
//    only copies from it.
//  - Clock: the audio device drives the clock when audio is playing (no
//    drift between picture and sound); otherwise a monotonic timer.
//  - UI thread: a precise timer picks the frame for the current clock time
//    and drops frames that are late.

#include "AudioOutput.h"
#include "RenderContext.h"

#include <QCache>
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QTimer>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace mf {

class PlaybackEngine : public QObject {
    Q_OBJECT
public:
    struct Options {
        bool audio = true;
        bool nullAudioDevice = false; // tests: real-time audio clock without a sound card
        int decoderThreads = 2;
    };

    struct Stats {
        int displayedFrames = 0;
        int droppedFrames = 0;
        int cachedFrames = 0;
        qint64 cacheBytes = 0;
        bool audioActive = false;
        int audioUnderruns = 0;
        double renderMsAvg = 0.0;
    };

    explicit PlaybackEngine(const Options& options, QObject* parent = nullptr);
    explicit PlaybackEngine(QObject* parent = nullptr);
    ~PlaybackEngine() override;

    void setContext(RenderContextPtr ctx);
    RenderContextPtr context() const { return m_uiCtx; }
    void setPreviewScale(double scale); // 1.0, 0.5, 0.25
    double previewScale() const { return m_uiScale; }
    void setCacheLimit(qint64 bytes);

    Flicks position() const { return m_position; }
    Flicks duration() const;
    bool isPlaying() const { return m_playing; }
    Stats stats() const;

public slots:
    void seek(Flicks t);
    void play();
    void pause();
    void togglePlay();
    void stepFrames(int frames);

signals:
    void frameReady(const QImage& frame, qint64 time);
    void positionChanged(qint64 time);
    void playingChanged(bool playing);

private:
    struct Queued {
        std::int64_t index;
        QImage image;
    };

    void renderLoop();
    void audioLoop();
    void tick();
    void startPlayback();
    void stopPlayback();
    Flicks clockNow() const;
    QSize outputSize(const RenderContext& ctx, double scale) const;
    Rational fps() const;

    Options m_opt;

    // UI-thread state
    RenderContextPtr m_uiCtx;
    double m_uiScale = 0.5;
    bool m_playing = false;
    Flicks m_position = 0;
    Flicks m_playStart = 0;
    std::int64_t m_lastShown = -1;
    qint64 m_lastPositionSignal = 0;
    QTimer m_timer;
    QElapsedTimer m_wall;
    std::int64_t m_audioConsumedAtStart = 0;
    bool m_audioActive = false;
    int m_displayed = 0;
    int m_dropped = 0;

    // Shared with the render thread (guarded by m_mutex)
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    RenderContextPtr m_ctx;
    double m_scale = 0.5;
    bool m_quit = false;
    bool m_seekPending = false;
    Flicks m_seekTarget = 0;
    bool m_renderPlaying = false;
    std::int64_t m_nextFrame = 0;
    std::deque<Queued> m_queue;
    QCache<std::int64_t, QImage> m_cache;
    double m_renderMsTotal = 0;
    int m_renderCount = 0;
    double m_renderMsRecent = 0; // moving average (render-ahead when slower than real time)
    std::atomic<quint64> m_generation{1};
    std::atomic<std::int64_t> m_displayFrame{0};
    std::thread m_renderThread;

    // Audio
    std::mutex m_audioCtxMutex;
    RenderContextPtr m_audioCtx;
    std::atomic<bool> m_audioRun{false};
    std::atomic<std::int64_t> m_audioNextSample{0};
    std::thread m_audioThread;
    AudioRing m_ring;
    AudioOutput m_output;
};

} // namespace mf
