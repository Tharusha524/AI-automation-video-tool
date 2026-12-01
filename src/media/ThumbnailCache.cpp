#include "ThumbnailCache.h"

#include "Thumbnailer.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>

namespace mf {

ThumbnailCache::ThumbnailCache(const QString& cacheDir, QObject* parent)
    : QObject(parent)
    , m_dir(QDir(cacheDir).filePath(QStringLiteral("thumbs")))
    , m_memory(64 * 1024) // ~64 MB of decoded thumbnails
    , m_pool(new QThreadPool(this))
{
    QDir().mkpath(m_dir);
    m_pool->setMaxThreadCount(2);
}

ThumbnailCache::~ThumbnailCache()
{
    m_pool->clear();
    m_pool->waitForDone();
}

QString ThumbnailCache::keyFor(const MediaItem& item)
{
    // Changes when the file is replaced or edited, so stale thumbnails are never shown.
    const QString source = QStringLiteral("v1|%1|%2|%3")
                               .arg(mediaPathKey(item.path))
                               .arg(item.fileSize)
                               .arg(item.fileModified.toMSecsSinceEpoch());
    return QString::fromLatin1(QCryptographicHash::hash(source.toUtf8(), QCryptographicHash::Sha1).toHex());
}

QString ThumbnailCache::filePathFor(const MediaItem& item) const
{
    const QString key = keyFor(item);
    return QDir(m_dir).filePath(key.left(2) + QLatin1Char('/') + key + QStringLiteral(".jpg"));
}

void ThumbnailCache::storeInMemory(const QString& key, const QImage& img)
{
    QMutexLocker lock(&m_mutex);
    m_memory.insert(key, new QImage(img), std::max<qsizetype>(1, img.sizeInBytes() / 1024));
}

QImage ThumbnailCache::cached(const MediaItem& item)
{
    const QString key = keyFor(item);
    {
        QMutexLocker lock(&m_mutex);
        if (const QImage* img = m_memory.object(key))
            return *img;
    }
    const QString file = filePathFor(item);
    if (!QFileInfo::exists(file))
        return {};
    QImage img(file);
    if (!img.isNull())
        storeInMemory(key, img);
    return img;
}

QImage ThumbnailCache::getOrCreate(const MediaItem& item, QString* error)
{
    QImage img = cached(item);
    if (!img.isNull())
        return img;

    img = makePreviewImage(item, QSize(kWidth, kHeight), error);
    if (img.isNull())
        return {};

    // Flatten transparency (SVG/PNG logos) onto a neutral checkerboard-free dark tile.
    QImage flat(img.size(), QImage::Format_RGB32);
    flat.fill(QColor(0x2a, 0x2d, 0x33));
    {
        QPainter p(&flat);
        p.drawImage(0, 0, img);
    }

    const QString file = filePathFor(item);
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile out(file);
    if (out.open(QIODevice::WriteOnly) && flat.save(&out, "JPG", 85))
        out.commit();
    else
        qWarning() << "Could not write thumbnail" << file;

    storeInMemory(keyFor(item), flat);
    return flat;
}

void ThumbnailCache::requestAsync(const MediaItem& item)
{
    const QString key = keyFor(item);
    {
        QMutexLocker lock(&m_mutex);
        if (m_pending.contains(key))
            return;
        m_pending.insert(key);
    }
    QPointer<ThumbnailCache> self(this);
    m_pool->start([self, item, key] {
        if (!self)
            return;
        QString err;
        const QImage img = self->getOrCreate(item, &err);
        if (img.isNull())
            qWarning() << "Thumbnail failed for" << item.path << ":" << err;
        if (!self)
            return;
        {
            QMutexLocker lock(&self->m_mutex);
            self->m_pending.remove(key);
        }
        QMetaObject::invokeMethod(self, [self, id = item.id] {
            if (self)
                emit self->thumbnailReady(id);
        }, Qt::QueuedConnection);
    });
}

void ThumbnailCache::clearMemory()
{
    QMutexLocker lock(&m_mutex);
    m_memory.clear();
}

qint64 ThumbnailCache::clearDisk()
{
    const qint64 before = diskUsageBytes();
    clearMemory();
    QDir(m_dir).removeRecursively();
    QDir().mkpath(m_dir);
    return before - diskUsageBytes();
}

qint64 ThumbnailCache::diskUsageBytes() const
{
    qint64 total = 0;
    QDirIterator it(m_dir, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

} // namespace mf
