#pragma once
// Creates still images for media items: video poster frames (FFmpeg),
// downscaled photos, rasterized SVGs and a generated tile for audio files.

#include "MediaItem.h"

#include <QImage>
#include <QSize>

namespace mf {

// Decodes the frame shown at time `at` (or the closest frame before it),
// scaled to fit within maxSize, preserving the display aspect ratio.
QImage decodeVideoFrame(const QString& path, Flicks at, QSize maxSize, QString* error = nullptr);

// Loads an image file scaled to fit within maxSize (memory-friendly for huge photos).
QImage loadScaledImage(const QString& path, QSize maxSize, QString* error = nullptr);

QImage renderSvg(const QString& path, QSize maxSize, QString* error = nullptr);

QImage makeAudioTile(const MediaItem& item, QSize size);

// Picks the right method for the item's type. For video, uses a frame at 10%
// of the duration (max 5 s in) to avoid black opening frames.
QImage makePreviewImage(const MediaItem& item, QSize maxSize, QString* error = nullptr);

} // namespace mf
