#pragma once
// Reads technical information about a media file (resolution, frame rate,
// duration, codecs, audio format). Thread-safe; runs on worker threads.

#include "MediaItem.h"

namespace mf {

struct ProbeResult {
    bool ok = false;
    QString error;
    MediaType type = MediaType::Unknown;
    MediaInfo info;
};

ProbeResult probeMedia(const QString& path);

} // namespace mf
