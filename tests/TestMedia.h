#pragma once
// Real media fixtures generated once per run with ffmpeg.exe (no binary files
// are committed to the repository).

#include <QImage>
#include <QString>
#include <QStringList>

namespace mf::test {

struct Media {
    QString dir;
    QString video;       // 320x240, 25 fps, 2 s, H.264 + AAC
    QString ntscVideo;   // 29.97 fps
    QString vertical;    // 180x320, 30 fps
    QString wav;         // 1.5 s, 48 kHz stereo
    QString mp3;
    QString png;         // 640x360
    QString svg;
    QString corrupt;     // .mp4 extension, garbage content
    QString unicode;     // non-ASCII (Sinhala) file name
    QString textFile;    // unsupported type
    QString numbered;    // 64x64, 25 fps, 150 frames; frame N has colour (N%16*16+8, N/16*16+8, 0); GOP 25
    QString hd;          // 1920x1080, 30 fps, 4 s, H.264 (performance tests)
    QString loudWav;     // 2 s, 48 kHz stereo; left = 0.5 sine, right = silence
};

// Frame index encoded in a frame of `numbered` (or -1 if unreadable).
int frameIndexFromColour(const QImage& img);

// Creates the fixtures (once) and returns their paths. Fails the test run if
// FFmpeg cannot generate them.
const Media& media();

// Generates `count` extra copies of the video/png for bulk-import tests.
QStringList makeBulkSet(const QString& dir, int count);

} // namespace mf::test
