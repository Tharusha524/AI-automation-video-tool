#pragma once
// Background render queue: exports jobs one at a time on a worker thread so
// editing continues meanwhile. Each job keeps a snapshot of the timeline taken
// when it was queued (later edits don't change it). The first export with
// "automatic" encoder choice measures the available encoders once; results
// are kept (see benchmark()) so the app can store them.

#include "Exporter.h"

#include <QDateTime>
#include <QObject>
#include <QVector>

#include <atomic>
#include <thread>

namespace mf {

class RenderQueue : public QObject {
    Q_OBJECT
public:
    enum class Status { Queued, Testing, Rendering, Done, Failed, Cancelled };
    struct Job {
        int id = 0;
        QString name;
        ExportSettings settings;
        RenderContextPtr ctx;
        Status status = Status::Queued;
        ExportProgress progress;
        ExportResult result;
        QDateTime added;
    };

    explicit RenderQueue(QObject* parent = nullptr);
    ~RenderQueue() override; // cancels and waits for the running job

    int add(const QString& name, RenderContextPtr ctx, const ExportSettings& settings);
    void cancel(int id);     // queued: skipped; running: stops and removes its partial file
    void cancelAll();
    bool remove(int id);     // finished or queued jobs only
    void clearFinished();

    const QVector<Job>& jobs() const { return m_jobs; }
    const Job* job(int id) const;
    bool isBusy() const { return m_running >= 0; }
    int pendingCount() const;

    void setBenchmark(const QHash<QString, double>& bench) { m_bench = bench; }
    QHash<QString, double> benchmark() const { return m_bench; }

    // Waits (processing events) until nothing is queued or running. For tests.
    bool waitForIdle(int timeoutMs);

    static QString statusText(const Job& job);

signals:
    void jobAdded(int id);
    void jobChanged(int id);
    void jobRemoved(int id);
    void jobFinished(int id);
    void benchmarkUpdated();
    void idle();

private:
    Job* find(int id);
    void startNext();
    void finish(int id, const ExportResult& r);

    QVector<Job> m_jobs;
    int m_nextId = 1;
    int m_running = -1;
    std::thread m_thread;
    std::atomic<bool> m_cancel{false};
    QHash<QString, double> m_bench;
};

} // namespace mf
