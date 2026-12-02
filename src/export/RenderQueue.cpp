#include "RenderQueue.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QThread>

namespace mf {

namespace {
QString clock(double seconds)
{
    const int s = int(std::lround(std::max(0.0, seconds)));
    return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                     : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}
} // namespace

RenderQueue::RenderQueue(QObject* parent) : QObject(parent) {}

RenderQueue::~RenderQueue()
{
    m_cancel = true;
    if (m_thread.joinable())
        m_thread.join();
}

RenderQueue::Job* RenderQueue::find(int id)
{
    for (Job& j : m_jobs)
        if (j.id == id)
            return &j;
    return nullptr;
}

const RenderQueue::Job* RenderQueue::job(int id) const
{
    for (const Job& j : m_jobs)
        if (j.id == id)
            return &j;
    return nullptr;
}

int RenderQueue::pendingCount() const
{
    int n = 0;
    for (const Job& j : m_jobs)
        n += j.status == Status::Queued || j.status == Status::Testing || j.status == Status::Rendering;
    return n;
}

int RenderQueue::add(const QString& name, RenderContextPtr ctx, const ExportSettings& settings)
{
    Job j;
    j.id = m_nextId++;
    j.name = name;
    j.settings = settings;
    j.ctx = std::move(ctx);
    j.added = QDateTime::currentDateTime();
    j.progress.totalFrames = j.ctx ? exportFrameCount(*j.ctx, settings) : 0;
    m_jobs.push_back(j);
    emit jobAdded(j.id);
    startNext();
    return j.id;
}

void RenderQueue::cancel(int id)
{
    Job* j = find(id);
    if (!j)
        return;
    if (j->status == Status::Queued) {
        j->status = Status::Cancelled;
        j->result.cancelled = true;
        emit jobChanged(id);
    } else if (id == m_running) {
        m_cancel = true;
    }
}

void RenderQueue::cancelAll()
{
    for (const Job& j : QVector<Job>(m_jobs))
        cancel(j.id);
}

bool RenderQueue::remove(int id)
{
    if (id == m_running)
        return false;
    for (int i = 0; i < m_jobs.size(); ++i)
        if (m_jobs[i].id == id) {
            m_jobs.removeAt(i);
            emit jobRemoved(id);
            return true;
        }
    return false;
}

void RenderQueue::clearFinished()
{
    for (const Job& j : QVector<Job>(m_jobs))
        if (j.status == Status::Done || j.status == Status::Failed || j.status == Status::Cancelled)
            remove(j.id);
}

void RenderQueue::startNext()
{
    if (m_running >= 0)
        return;
    Job* next = nullptr;
    for (Job& j : m_jobs)
        if (j.status == Status::Queued) {
            next = &j;
            break;
        }
    if (!next) {
        emit idle();
        return;
    }
    if (m_thread.joinable())
        m_thread.join();
    m_running = next->id;
    m_cancel = false;
    const int id = next->id;
    const RenderContextPtr ctx = next->ctx;
    const ExportSettings settings = next->settings;
    QHash<QString, double> bench = m_bench;

    // Encoders not measured yet are tested first (only for automatic choice).
    QStringList untested;
    if (settings.encoder.isEmpty())
        for (const EncoderInfo& e : availableEncoders(settings.codec))
            if (!bench.contains(e.name))
                untested << e.name;
    next->status = untested.isEmpty() ? Status::Rendering : Status::Testing;
    emit jobChanged(id);

    m_thread = std::thread([this, id, ctx, settings, bench, untested]() mutable {
        if (!untested.isEmpty()) {
            for (const QString& name : untested) {
                if (m_cancel)
                    break;
                const EncoderBenchmark b = benchmarkEncoder(name, exportSize(*ctx, settings).boundedTo({1920, 1080}), 45);
                bench[name] = b.ok ? b.fps : -1.0;
                qInfo().noquote() << QStringLiteral("Encoder test: %1 %2")
                                         .arg(name, b.ok ? QStringLiteral("%1 fps").arg(b.fps, 0, 'f', 1) : QStringLiteral("failed: ") + b.error);
            }
            QMetaObject::invokeMethod(this, [this, id, bench] {
                for (auto it = bench.cbegin(); it != bench.cend(); ++it)
                    m_bench[it.key()] = it.value();
                emit benchmarkUpdated();
                if (Job* j = find(id); j && j->status == Status::Testing) {
                    j->status = Status::Rendering;
                    emit jobChanged(id);
                }
            }, Qt::QueuedConnection);
        }
        const ExportResult r = exportVideo(
            *ctx, settings, bench,
            [this, id](const ExportProgress& p) {
                QMetaObject::invokeMethod(this, [this, id, p] {
                    if (Job* j = find(id)) {
                        j->progress = p;
                        emit jobChanged(id);
                    }
                }, Qt::QueuedConnection);
            },
            &m_cancel);
        QMetaObject::invokeMethod(this, [this, id, r] { finish(id, r); }, Qt::QueuedConnection);
    });
}

void RenderQueue::finish(int id, const ExportResult& r)
{
    if (m_thread.joinable())
        m_thread.join();
    m_running = -1;
    if (Job* j = find(id)) {
        j->result = r;
        j->status = r.ok ? Status::Done : r.cancelled ? Status::Cancelled : Status::Failed;
        if (r.ok)
            j->progress.frame = j->progress.totalFrames = r.frames;
        if (r.ok)
            qInfo().noquote() << QStringLiteral("Exported %1 with %2: %3 frames in %4 s (%5 fps), %6 bytes")
                                     .arg(QDir::toNativeSeparators(r.path), r.encoder)
                                     .arg(r.frames)
                                     .arg(r.seconds, 0, 'f', 1)
                                     .arg(r.seconds > 0 ? r.frames / r.seconds : 0, 0, 'f', 1)
                                     .arg(r.bytes);
        else if (!r.cancelled)
            qWarning().noquote() << "Export failed:" << r.error;
        for (const QString& w : r.warnings)
            qWarning().noquote() << "Export:" << w;
        emit jobChanged(id);
        emit jobFinished(id);
    }
    startNext();
}

bool RenderQueue::waitForIdle(int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (pendingCount() > 0 && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(5);
    }
    QCoreApplication::processEvents();
    return pendingCount() == 0;
}

QString RenderQueue::statusText(const Job& j)
{
    switch (j.status) {
    case Status::Queued:
        return tr("Waiting");
    case Status::Testing:
        return tr("Testing encoders (first export only)…");
    case Status::Rendering: {
        const ExportProgress& p = j.progress;
        if (p.totalFrames <= 0 || p.frame <= 0)
            return tr("Starting…");
        QString s = tr("%1%").arg(100 * p.frame / p.totalFrames);
        if (p.fps > 0)
            s += tr("  ·  %1 fps").arg(p.fps, 0, 'f', 1);
        if (p.etaSeconds >= 0)
            s += tr("  ·  %1 left").arg(clock(p.etaSeconds));
        return s;
    }
    case Status::Done:
        return tr("Done in %1  ·  %2 MB  ·  %3")
            .arg(clock(j.result.seconds))
            .arg(double(j.result.bytes) / (1 << 20), 0, 'f', 1)
            .arg(encoderInfo(j.result.encoder) ? encoderInfo(j.result.encoder)->label : j.result.encoder);
    case Status::Failed:
        return tr("Failed: %1").arg(j.result.error);
    case Status::Cancelled:
        return tr("Cancelled");
    }
    return {};
}

} // namespace mf
