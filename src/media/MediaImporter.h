#pragma once
// Imports files in the background: expands folders, probes each file with
// FFmpeg and creates its thumbnail on a bounded worker pool, so the UI never
// blocks. Results are delivered on the UI thread as one batch, which the UI
// turns into a single undoable "Import" command.

#include "MediaItem.h"

#include <QFutureWatcher>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVector>

class QThreadPool;

namespace mf {

class ThumbnailCache;

struct ImportOutcome {
    MediaItem item;   // valid when error is empty
    QString path;
    QString error;
};

struct ImportBatchResult {
    QVector<MediaItem> imported;
    QStringList failed;      // "file name: reason"
    QStringList skipped;     // duplicates / unsupported
    bool canceled = false;
};

class MediaImporter : public QObject {
    Q_OBJECT
public:
    explicit MediaImporter(ThumbnailCache* thumbs, QObject* parent = nullptr);
    ~MediaImporter() override;

    void setThreadCount(int n);

    // Expands folders recursively; returns supported files, reports the rest.
    static QStringList expandPaths(const QStringList& paths, QStringList* unsupported = nullptr);
    // Synchronous import of one file (used by the worker pool and tests).
    static ImportOutcome importOne(const QString& path, ThumbnailCache* thumbs);

    // Starts (or queues) a batch. `existing` holds mediaPathKey()s already in the project.
    void import(const QStringList& paths, const QSet<QString>& existing);
    void cancel();
    bool isBusy() const;

signals:
    void progress(int done, int total);
    void batchFinished(const mf::ImportBatchResult& result);

private:
    void startNext();
    void onFinished();

    struct Pending {
        QStringList files;
        QStringList skipped;
    };

    ThumbnailCache* m_thumbs;
    QThreadPool* m_pool;
    QFutureWatcher<ImportOutcome> m_watcher;
    QVector<Pending> m_queue;
    Pending m_current;
    bool m_running = false;
};

} // namespace mf

Q_DECLARE_METATYPE(mf::ImportBatchResult)
