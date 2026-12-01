#pragma once
// Finds replacements for missing media by searching a folder (recursively)
// for files with the same name. When the original file size is known, the
// size must match too, which avoids linking to a different file that merely
// shares a name.

#include "MediaItem.h"

#include <QHash>
#include <QVector>

namespace mf {

// Returns mediaId -> found path.
QHash<QString, QString> findRelinkCandidates(const QVector<MediaItem>& missing, const QString& folder,
                                             int maxDepth = 8);

} // namespace mf
