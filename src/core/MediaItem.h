#pragma once

#include "Flicks.h"

#include <QDateTime>
#include <QString>
#include <QStringList>

namespace mf {

enum class MediaType { Unknown = 0, Video = 1, Audio = 2, Image = 3, Vector = 4 };

struct MediaInfo {
    int width = 0;
    int height = 0;
    Rational frameRate{0, 1};
    Flicks duration = 0;
    QString container;
    QString videoCodec;
    QString audioCodec;
    QString pixelFormat;
    int sampleRate = 0;
    int channels = 0;
    qint64 bitRate = 0;
    bool hasVideo = false;
    bool hasAudio = false;
};

struct MediaItem {
    QString id;            // stable UUID
    QString path;          // absolute path, forward slashes
    MediaType type = MediaType::Unknown;
    qint64 fileSize = 0;
    QDateTime fileModified;
    QDateTime importedAt;
    MediaInfo info;
    bool missing = false;  // runtime state, recomputed on load

    QString displayName() const;
};

QString mediaTypeName(MediaType type);
MediaType mediaTypeFromExtension(const QString& suffix);
bool isSupportedMediaFile(const QString& path);
QStringList supportedMediaFilters();   // for file dialogs ("*.mp4", ...)

// Normalized path used for storage and duplicate detection.
QString normalizedMediaPath(const QString& path);
// Key used to compare paths (case-insensitive on Windows).
QString mediaPathKey(const QString& path);

} // namespace mf
