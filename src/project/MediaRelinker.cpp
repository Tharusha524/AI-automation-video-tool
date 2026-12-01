#include "MediaRelinker.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>

namespace mf {

QHash<QString, QString> findRelinkCandidates(const QVector<MediaItem>& missing, const QString& folder, int maxDepth)
{
    QHash<QString, QString> found;
    if (missing.isEmpty())
        return found;

    // file name (lower case) -> items still looking for a match
    QMultiHash<QString, const MediaItem*> wanted;
    for (const MediaItem& m : missing)
        wanted.insert(QFileInfo(m.path).fileName().toLower(), &m);

    const QString root = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    const int rootDepth = root.count(QLatin1Char('/'));
    QDirIterator it(root, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext() && found.size() < missing.size()) {
        const QString path = it.next();
        if (path.count(QLatin1Char('/')) - rootDepth > maxDepth)
            continue;
        const QFileInfo fi = it.fileInfo();
        const QString key = fi.fileName().toLower();
        if (!wanted.contains(key))
            continue;
        const auto candidates = wanted.values(key);
        for (const MediaItem* m : candidates) {
            if (found.contains(m->id))
                continue;
            if (m->fileSize > 0 && fi.size() != m->fileSize)
                continue;
            found.insert(m->id, QDir::cleanPath(fi.absoluteFilePath()));
            break;
        }
    }
    return found;
}

} // namespace mf
