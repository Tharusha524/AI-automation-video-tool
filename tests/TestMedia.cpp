#include "TestMedia.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QPainter>
#include <QProcess>

#include <gtest/gtest.h>

namespace mf::test {

namespace {

bool runFfmpeg(const QStringList& args, const QString& out)
{
    if (QFileInfo(out).size() > 0)
        return true;
    QProcess p;
    p.start(QStringLiteral(MF_TEST_FFMPEG_EXE), QStringList{"-hide_banner", "-loglevel", "error", "-y"} + args + QStringList{out});
    if (!p.waitForFinished(60000) || p.exitCode() != 0) {
        ADD_FAILURE() << "ffmpeg failed for " << out.toStdString() << ": " << p.readAllStandardError().toStdString();
        return false;
    }
    return true;
}

Media build()
{
    Media m;
    m.dir = QStringLiteral(MF_TEST_MEDIA_DIR);
    QDir().mkpath(m.dir);
    QDir d(m.dir);
    m.video = d.filePath("video.mp4");
    m.ntscVideo = d.filePath("ntsc.mp4");
    m.vertical = d.filePath("vertical.mp4");
    m.wav = d.filePath("tone.wav");
    m.mp3 = d.filePath("tone.mp3");
    m.png = d.filePath("picture.png");
    m.svg = d.filePath("logo.svg");
    m.corrupt = d.filePath("corrupt.mp4");
    m.unicode = d.filePath(QStringLiteral("සිංහල වීඩියෝ.mp4"));
    m.textFile = d.filePath("notes.txt");

    runFfmpeg({"-f", "lavfi", "-i", "testsrc2=size=320x240:rate=25:duration=2", "-f", "lavfi", "-i",
               "sine=frequency=440:duration=2:sample_rate=48000", "-c:v", "libopenh264", "-b:v", "400k",
               "-pix_fmt", "yuv420p", "-c:a", "aac", "-shortest"},
              m.video);
    runFfmpeg({"-f", "lavfi", "-i", "testsrc2=size=320x240:rate=30000/1001:duration=1", "-c:v", "libopenh264",
               "-b:v", "300k", "-pix_fmt", "yuv420p"},
              m.ntscVideo);
    runFfmpeg({"-f", "lavfi", "-i", "testsrc2=size=180x320:rate=30:duration=1", "-c:v", "libopenh264", "-b:v",
               "200k", "-pix_fmt", "yuv420p"},
              m.vertical);
    runFfmpeg({"-f", "lavfi", "-i", "sine=frequency=330:duration=1.5:sample_rate=48000", "-ac", "2", "-c:a",
               "pcm_s16le"},
              m.wav);
    runFfmpeg({"-f", "lavfi", "-i", "sine=frequency=550:duration=1.5:sample_rate=44100", "-c:a", "libmp3lame",
               "-b:a", "96k"},
              m.mp3);

    if (!QFileInfo::exists(m.png)) {
        QImage img(640, 360, QImage::Format_RGB32);
        img.fill(QColor(40, 90, 160));
        QPainter p(&img);
        p.fillRect(100, 80, 200, 120, Qt::yellow);
        p.end();
        img.save(m.png);
    }
    auto writeText = [](const QString& path, const QByteArray& data) {
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(data);
    };
    writeText(m.svg, R"(<svg xmlns="http://www.w3.org/2000/svg" width="400" height="200" viewBox="0 0 400 200">
<rect width="400" height="200" rx="24" fill="#3d8bfd"/><circle cx="100" cy="100" r="60" fill="#fff"/></svg>)");
    writeText(m.corrupt, QByteArray(4096, '\x5a'));
    writeText(m.textFile, "not media");
    if (!QFileInfo::exists(m.unicode))
        QFile::copy(m.video, m.unicode);
    return m;
}

} // namespace

const Media& media()
{
    static const Media m = build();
    return m;
}

QStringList makeBulkSet(const QString& dir, int count)
{
    const Media& m = media();
    QDir().mkpath(dir);
    QStringList out;
    for (int i = 0; i < count; ++i) {
        const QString src = (i % 2 == 0) ? m.video : m.png;
        const QString dst = QDir(dir).filePath(QStringLiteral("bulk_%1.%2").arg(i, 2, 10, QLatin1Char('0'))
                                                   .arg(QFileInfo(src).suffix()));
        QFile::copy(src, dst);
        out << dst;
    }
    return out;
}

} // namespace mf::test
