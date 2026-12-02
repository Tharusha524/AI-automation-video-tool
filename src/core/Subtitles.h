#pragma once
// Subtitles: segments (from speech recognition or typed), subtitle text
// layers on the timeline, and SubRip (.srt) files.

#include "Flicks.h"

#include <QString>
#include <QVector>

namespace mf {

struct SubtitleSegment {
    Flicks start = 0;
    Flicks end = 0;
    QString text;
};

// Key in a text clip's content marking it as a subtitle (for .srt export).
inline constexpr const char* kSubtitleKey = "subtitle";

// Tidies recognised segments: trims text, drops empty / bracketed noise
// tags ("[MUSIC]", "(laughs)"), enforces a minimum display time without
// overlapping the next line.
QVector<SubtitleSegment> cleanSubtitles(QVector<SubtitleSegment> segments, Flicks minDuration);

// "00:01:02,345" timestamps, numbered entries.
QString toSrt(const QVector<SubtitleSegment>& segments);
QVector<SubtitleSegment> fromSrt(const QString& text);

} // namespace mf
