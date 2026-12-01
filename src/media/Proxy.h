#pragma once
// Proxy media: small editing copies of heavy footage (4K, HEVC, 10-bit...).
//
// Format: MJPEG video in Matroska, 540 lines high. MJPEG is all-intra (every
// frame is a keyframe), so seeking and scrubbing are instant, decoding is
// cheap, and it carries no codec-patent concerns. Audio is always read from
// the original file. Timestamps match the original, so a proxy can replace
// the original at any time.

#include "MediaItem.h"

#include <QObject>
#include <QSet>

#include <atomic>
#include <functional>

class QThreadPool;

namespace mf {

struct ProxyResult {
    bool ok = false;
    QString error;
    int frames = 0;
};

// Blocking. progress(0..1) is called from the calling thread.
ProxyResult generateProxy(const QString& source, const QString& target, int height,
                          const std::atomic<bool>* cancel = nullptr,
                          const std::function<void(double)>& progress = {});

// Should this media get a proxy automatically?
bool proxyRecommended(const MediaItem& item);

class ProxyManager : public QObject {
    Q_OBJECT
public:
    static constexpr int kProxyHeight = 540;

    explicit ProxyManager(const QString& proxyDir, QObject* parent = nullptr);
    ~ProxyManager() override;

    QString proxyPathFor(const MediaItem& item) const;
    bool hasProxy(const MediaItem& item) const;
    bool isQueued(const QString& mediaId) const { return m_queued.contains(mediaId); }
    void request(const MediaItem& item);
    bool remove(const MediaItem& item);
    void cancelAll();

signals:
    void progress(const QString& mediaId, double fraction);
    void finished(const QString& mediaId, bool ok, const QString& error);

private:
    QString m_dir;
    QThreadPool* m_pool;
    QSet<QString> m_queued;
    std::atomic<bool> m_cancel{false};
};

} // namespace mf
