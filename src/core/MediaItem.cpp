#include "MediaItem.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

namespace mf {

namespace {
const QSet<QString>& videoExts()
{
    static const QSet<QString> s = {"mp4", "mov", "m4v", "mkv", "webm", "avi", "wmv", "mts", "m2ts",
                                    "ts", "mpg", "mpeg", "flv", "3gp", "gif", "mxf"};
    return s;
}
const QSet<QString>& audioExts()
{
    static const QSet<QString> s = {"mp3", "wav", "aac", "m4a", "flac", "ogg", "opus", "wma", "aif", "aiff"};
    return s;
}
const QSet<QString>& imageExts()
{
    static const QSet<QString> s = {"png", "jpg", "jpeg", "bmp", "webp", "tif", "tiff", "tga"};
    return s;
}
const QSet<QString>& vectorExts()
{
    static const QSet<QString> s = {"svg", "svgz"};
    return s;
}
} // namespace

QString MediaItem::displayName() const
{
    return QFileInfo(path).fileName();
}

QString mediaTypeName(MediaType type)
{
    switch (type) {
    case MediaType::Video: return QStringLiteral("Video");
    case MediaType::Audio: return QStringLiteral("Audio");
    case MediaType::Image: return QStringLiteral("Image");
    case MediaType::Vector: return QStringLiteral("Vector (SVG)");
    case MediaType::Unknown: break;
    }
    return QStringLiteral("Unknown");
}

MediaType mediaTypeFromExtension(const QString& suffix)
{
    const QString s = suffix.toLower();
    if (videoExts().contains(s)) return MediaType::Video;
    if (audioExts().contains(s)) return MediaType::Audio;
    if (imageExts().contains(s)) return MediaType::Image;
    if (vectorExts().contains(s)) return MediaType::Vector;
    return MediaType::Unknown;
}

bool isSupportedMediaFile(const QString& path)
{
    return mediaTypeFromExtension(QFileInfo(path).suffix()) != MediaType::Unknown;
}

QStringList supportedMediaFilters()
{
    QStringList out;
    for (const auto* set : {&videoExts(), &audioExts(), &imageExts(), &vectorExts()})
        for (const QString& e : *set)
            out << QStringLiteral("*.") + e;
    out.sort();
    return out;
}

QString normalizedMediaPath(const QString& path)
{
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QString mediaPathKey(const QString& path)
{
#ifdef Q_OS_WIN
    return normalizedMediaPath(path).toLower();
#else
    return normalizedMediaPath(path);
#endif
}

} // namespace mf
