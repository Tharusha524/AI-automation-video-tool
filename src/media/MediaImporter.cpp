#include "MediaImporter.h"

#include "MediaProbe.h"
#include "ThumbnailCache.h"

#include <QDirIterator>
#include <QFileInfo>
#include <QThreadPool>
#include <QUuid>
#include <QtConcurrent/QtConcurrentMap>

namespace mf {

MediaImporter::MediaImporter(ThumbnailCache* thumbs, QObject* parent)
    : QObject(parent), m_thumbs(thumbs), m_pool(new QThreadPool(this))
{
    qRegisterMetaType<mf::ImportBatchResult>();
    m_pool->setMaxThreadCount(4);
    // Background work must never compete with the UI thread for the CPU.
    m_pool->setThreadPriority(QThread::LowPriority);
    connect(&m_watcher, &QFutureWatcher<ImportOutcome>::progressValueChanged, this,
            [this](int v) { emit progress(v, m_watcher.progressMaximum()); });
    connect(&m_watcher, &QFutureWatcher<ImportOutcome>::finished, this, &MediaImporter::onFinished);
}

MediaImporter::~MediaImporter()
{
    m_queue.clear();
    m_watcher.cancel();
    m_watcher.waitForFinished();
}

void MediaImporter::setThreadCount(int n)
{
    m_pool->setMaxThreadCount(std::max(1, n));
}

QStringList MediaImporter::expandPaths(const QStringList& paths, QStringList* unsupported)
{
    QStringList files;
    for (const QString& p : paths) {
        const QFileInfo fi(p);
        if (fi.isDir()) {
            QDirIterator it(fi.absoluteFilePath(), QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString f = it.next();
                if (isSupportedMediaFile(f))
                    files << normalizedMediaPath(f);
            }
        } else if (fi.isFile()) {
            if (isSupportedMediaFile(p))
                files << normalizedMediaPath(p);
            else if (unsupported)
                *unsupported << fi.fileName();
        } else if (unsupported) {
            *unsupported << fi.fileName();
        }
    }
    return files;
}

ImportOutcome MediaImporter::importOne(const QString& path, ThumbnailCache* thumbs)
{
    ImportOutcome out;
    out.path = path;
    const ProbeResult probe = probeMedia(path);
    if (!probe.ok) {
        out.error = probe.error;
        return out;
    }
    const QFileInfo fi(path);
    MediaItem& m = out.item;
    m.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m.path = normalizedMediaPath(path);
    m.type = probe.type;
    m.info = probe.info;
    m.fileSize = fi.size();
    m.fileModified = fi.lastModified().toUTC();
    m.importedAt = QDateTime::currentDateTimeUtc();

    if (thumbs) {
        QString err;
        if (thumbs->getOrCreate(m, &err).isNull())
            qWarning() << "Thumbnail failed for" << path << ":" << err; // not fatal
    }
    return out;
}

void MediaImporter::import(const QStringList& paths, const QSet<QString>& existing)
{
    QStringList unsupported;
    const QStringList files = expandPaths(paths, &unsupported);

    Pending p;
    p.skipped = unsupported;
    QSet<QString> seen = existing;
    for (const QString& f : files) {
        const QString key = mediaPathKey(f);
        if (seen.contains(key)) {
            p.skipped << QFileInfo(f).fileName() + QStringLiteral(" (already imported)");
            continue;
        }
        seen.insert(key);
        p.files << f;
    }
    m_queue.push_back(p);
    if (!m_running)
        startNext();
}

void MediaImporter::startNext()
{
    if (m_queue.isEmpty()) {
        m_running = false;
        return;
    }
    m_current = m_queue.takeFirst();
    m_running = true;
    ThumbnailCache* thumbs = m_thumbs;
    m_watcher.setFuture(QtConcurrent::mapped(m_pool, m_current.files,
                                             [thumbs](const QString& f) { return importOne(f, thumbs); }));
}

void MediaImporter::onFinished()
{
    ImportBatchResult result;
    result.skipped = m_current.skipped;
    result.canceled = m_watcher.isCanceled();
    if (!result.canceled) {
        const QList<ImportOutcome> outcomes = m_watcher.future().results();
        for (const ImportOutcome& o : outcomes) {
            if (o.error.isEmpty())
                result.imported.push_back(o.item);
            else
                result.failed << QFileInfo(o.path).fileName() + QStringLiteral(": ") + o.error;
        }
    }
    m_running = false;
    emit batchFinished(result);
    startNext();
}

void MediaImporter::cancel()
{
    m_queue.clear();
    m_watcher.cancel();
}

bool MediaImporter::isBusy() const
{
    return m_running || !m_queue.isEmpty();
}

} // namespace mf
