#pragma once
// Two-level thumbnail cache: small in-memory LRU plus JPEG files on disk
// (<Cache>/thumbs). Thumbnails are generated on a background thread pool and
// never on the UI thread.

#include "MediaItem.h"

#include <QCache>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QSet>

class QThreadPool;

namespace mf {

class ThumbnailCache : public QObject {
    Q_OBJECT
public:
    static constexpr int kWidth = 384;
    static constexpr int kHeight = 216;

    explicit ThumbnailCache(const QString& cacheDir, QObject* parent = nullptr);
    ~ThumbnailCache() override;

    static QString keyFor(const MediaItem& item);
    QString filePathFor(const MediaItem& item) const;
    QString cacheDir() const { return m_dir; }

    // Memory or disk hit only; never generates. Safe from the UI thread.
    QImage cached(const MediaItem& item);
    // Returns the cached thumbnail or generates (and stores) it. Blocking;
    // call from worker threads.
    QImage getOrCreate(const MediaItem& item, QString* error = nullptr);
    // Generates in the background and emits thumbnailReady when done.
    void requestAsync(const MediaItem& item);

    void clearMemory();
    // Deletes all thumbnail files. Returns bytes freed.
    qint64 clearDisk();
    qint64 diskUsageBytes() const;

    QThreadPool* pool() const { return m_pool; }

signals:
    void thumbnailReady(const QString& mediaId);

private:
    void storeInMemory(const QString& key, const QImage& img);

    QString m_dir;
    QMutex m_mutex;
    QCache<QString, QImage> m_memory; // cost = KB
    QSet<QString> m_pending;
    QThreadPool* m_pool;
};

} // namespace mf
