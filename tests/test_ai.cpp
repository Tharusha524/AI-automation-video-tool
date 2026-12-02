// Phase 8 part 4: scene detection, subtitles (.srt), and the optional AI
// plugin (Whisper speech-to-text, U^2-Net background removal).

#include "AiService.h"
#include "AppSettings.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "Project.h"
#include "SceneDetect.h"
#include "Subtitles.h"
#include "TestMedia.h"
#include "TimelineCommands.h"
#include "TimelinePanel.h"
#include "TimelineWidget.h"
#include "UndoStack.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QProcess>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

// Three shots: red (2 s), moving test pattern (2 s), blue (2 s).
QString scenesVideo()
{
    const QString f = QDir(test::media().dir).filePath("three_scenes.mp4");
    if (!QFileInfo::exists(f)) {
        QProcess p;
        p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
                {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "color=c=0xc0392b:s=320x180:r=25:d=2",
                 "-f", "lavfi", "-i", "testsrc2=s=320x180:r=25:d=2", "-f", "lavfi", "-i", "color=c=0x2471a3:s=320x180:r=25:d=2",
                 "-filter_complex", "[0][1][2]concat=n=3:v=1:a=0,format=yuv420p", "-c:v", "libopenh264", "-b:v", "800k", f});
        p.waitForFinished(60000);
    }
    return f;
}

// Real speech, synthesised offline by Windows (System.Speech).
const char* kSentence = "Hello and welcome to Motion Forge Studio. The quick brown fox jumps over the lazy dog. "
                        "Thank you for watching.";
QString speechWav()
{
    const QString f = QDir(test::media().dir).filePath("speech_en.wav");
    if (!QFileInfo::exists(f)) {
        const QString script = QStringLiteral("Add-Type -AssemblyName System.Speech; "
                                              "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer; "
                                              "$s.SetOutputToWaveFile('%1'); $s.Speak('%2'); $s.Dispose()")
                                   .arg(QDir::toNativeSeparators(f), QString::fromLatin1(kSentence));
        QProcess p;
        p.start(QStringLiteral("powershell.exe"), {"-NoProfile", "-NonInteractive", "-Command", script});
        p.waitForFinished(60000);
    }
    return f;
}

QString whisperModel()
{
    const QString m = QStringLiteral("D:/devtools/models/whisper-small/model.bin");
    return QFileInfo::exists(m) ? m : QString();
}

QString u2netModel()
{
    const QString m = QStringLiteral("D:/devtools/models/u2net/model.onnx");
    return QFileInfo::exists(m) ? m : QString();
}
} // namespace

TEST(SceneDetect, FindsTheCutsBetweenShots)
{
    const QString video = scenesVideo();
    ASSERT_TRUE(QFileInfo::exists(video));
    const QVector<Flicks> cuts = detectSceneCuts(video, 0, 6 * S);
    ASSERT_EQ(cuts.size(), 2) << "two cuts, motion inside a shot is not a cut";
    EXPECT_NEAR(time::toSeconds(cuts[0]), 2.0, 0.041) << "within one frame (25 fps)";
    EXPECT_NEAR(time::toSeconds(cuts[1]), 4.0, 0.041);
    // A range inside one shot has no cuts.
    EXPECT_TRUE(detectSceneCuts(video, S / 2, S).isEmpty());
}

TEST(Subtitles, SrtRoundTripAndCleanup)
{
    QVector<SubtitleSegment> segs = {{S, 2 * S, "  Hello   world "}, {2 * S, 2 * S + S / 10, "Short"},
                                     {3 * S, 4 * S, "[MUSIC]"}, {5 * S, 7 * S, "Line two\nsecond row"}};
    const QVector<SubtitleSegment> clean = cleanSubtitles(segs, time::fromSeconds(0.7));
    ASSERT_EQ(clean.size(), 3) << "noise tags dropped";
    EXPECT_EQ(clean[0].text, "Hello world");
    EXPECT_EQ(clean[1].end - clean[1].start, time::fromSeconds(0.7)) << "short lines stay up long enough";
    const QString srt = toSrt(clean);
    EXPECT_TRUE(srt.startsWith("1\n00:00:01,000 --> 00:00:02,000\nHello world\n\n"));
    const QVector<SubtitleSegment> back = fromSrt(srt);
    ASSERT_EQ(back.size(), 3);
    EXPECT_EQ(back[2].text, "Line two second row");
    EXPECT_EQ(back[2].start, 5 * S);
}

TEST(AiPlugin, AppWorksWithoutThePlugin)
{
    AiService missing(QStringLiteral("D:/no/such/MotionForgeAI.dll"));
    EXPECT_FALSE(missing.available());
    EXPECT_TRUE(missing.status().contains("not installed")) << missing.status().toStdString();
    EXPECT_FALSE(missing.transcribe("x", std::vector<float>(16000, 0.f), "en").ok);
    QString err;
    EXPECT_TRUE(missing.removeBackground("x", QImage(8, 8, QImage::Format_RGB32), &err).isNull());
    EXPECT_FALSE(err.isEmpty());
}

TEST(AiPlugin, TranscribesRealSpeech)
{
    AiService ai;
    ASSERT_TRUE(ai.available()) << ai.status().toStdString();
    std::cout << "[ info ] " << ai.status().toStdString() << std::endl;
    const QString model = whisperModel();
    if (model.isEmpty())
        GTEST_SKIP() << "whisper-small model not found";
    const QString wav = speechWav();
    ASSERT_TRUE(QFileInfo::exists(wav)) << "Windows speech synthesis unavailable";
    const ImportOutcome o = MediaImporter::importOne(wav, nullptr);
    ASSERT_TRUE(o.error.isEmpty());
    const std::vector<float> audio = extractSpeechAudio(wav, 0, o.item.info.duration);
    ASSERT_GT(audio.size(), 16000u);
    QElapsedTimer t;
    t.start();
    int lastProgress = -1;
    const AiService::Transcript r = ai.transcribe(model, audio, "auto", [&](int p) { lastProgress = p; });
    const double sec = t.elapsed() / 1000.0;
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    QString text;
    for (const SubtitleSegment& s : r.segments) {
        text += s.text + " ";
        EXPECT_GE(s.start, 0);
        EXPECT_LE(s.end, o.item.info.duration + S);
        EXPECT_LE(s.text.trimmed().size(), 60) << "short subtitle lines";
    }
    std::cout << "[ perf ] whisper-small: " << time::toSeconds(o.item.info.duration) << " s of speech in " << sec
              << " s; language " << r.language.toStdString() << "; \"" << text.simplified().toStdString() << "\"" << std::endl;
    text = text.simplified();
    {
        QElapsedTimer t2;
        t2.start();
        const AiService::Transcript again = ai.transcribe(model, audio, "en");
        std::cout << "[ perf ] whisper-small again (model already loaded, language given): " << t2.elapsed() / 1000.0
                  << " s" << std::endl;
        EXPECT_TRUE(again.ok);
    }
    EXPECT_EQ(r.language, "en");
    EXPECT_TRUE(text.contains("quick brown fox", Qt::CaseInsensitive)) << text.toStdString();
    EXPECT_TRUE(text.contains("lazy dog", Qt::CaseInsensitive));
    EXPECT_GE(r.segments.size(), 3) << "split into subtitle-sized lines";
    // Cancel stops it.
    std::atomic<bool> cancel{true};
    const AiService::Transcript c = ai.transcribe(model, audio, "en", {}, &cancel);
    EXPECT_FALSE(c.ok);
    EXPECT_TRUE(c.cancelled);
}

TEST(AiPlugin, RemovesTheBackgroundOfAPhoto)
{
    AiService ai;
    ASSERT_TRUE(ai.available());
    const QString model = u2netModel();
    if (model.isEmpty())
        GTEST_SKIP() << "u2net model not found";
    // A product-style photo: a glossy orange ball on a soft grey studio backdrop.
    QImage img(640, 480, QImage::Format_RGB32);
    {
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        QLinearGradient bg(0, 0, 0, 480);
        bg.setColorAt(0, QColor(225, 228, 232));
        bg.setColorAt(1, QColor(170, 174, 180));
        p.fillRect(img.rect(), bg);
        QRadialGradient ball(QPointF(290, 200), 160, QPointF(250, 160));
        ball.setColorAt(0, QColor(255, 210, 120));
        ball.setColorAt(0.6, QColor(240, 120, 20));
        ball.setColorAt(1, QColor(150, 60, 10));
        p.setBrush(ball);
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(320, 240), 150, 150);
    }
    QElapsedTimer t;
    t.start();
    QString err;
    const QImage cut = ai.removeBackground(model, img, &err);
    ASSERT_FALSE(cut.isNull()) << err.toStdString();
    std::cout << "[ perf ] u2net background removal 640x480: " << t.elapsed() << " ms (incl. model load)" << std::endl;
    EXPECT_EQ(cut.size(), img.size());
    EXPECT_GT(qAlpha(cut.pixel(320, 240)), 200) << "subject kept";
    for (QPoint corner : {QPoint(10, 10), QPoint(630, 10), QPoint(10, 470), QPoint(630, 470)})
        EXPECT_LT(qAlpha(cut.pixel(corner)), 60) << "background removed at " << corner.x() << "," << corner.y();
}

TEST(MainWindow, ScenesSubtitlesAndCutoutsThroughTheApp)
{
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Ai.mfproj")));
    Project* p = w.project();
    // Scene split: one clip -> three shots, one undo step.
    const ImportOutcome v = MediaImporter::importOne(scenesVideo(), nullptr);
    p->insertMedia(0, v.item);
    const QStringList ids = timeline_ops::addMedia(*p, v.item.id, p->timeline()->trackIds(TrackType::Video)[0], {}, 0, 0);
    ASSERT_EQ(ids.size(), 1);
    const int before = p->undoStack()->count();
    EXPECT_EQ(w.splitAtSceneChanges(ids), 2);
    EXPECT_EQ(p->undoStack()->count(), before + 1);
    EXPECT_EQ(p->timeline()->track(p->timeline()->trackIds(TrackType::Video)[0])->clips.size(), 3);
    p->undoStack()->undo();
    EXPECT_EQ(p->timeline()->track(p->timeline()->trackIds(TrackType::Video)[0])->clips.size(), 1);

    if (!w.ai().available() || whisperModel().isEmpty() || u2netModel().isEmpty())
        GTEST_SKIP() << "AI plugin or models not available";
    // Subtitles from a speech clip, on their own track; export / import .srt.
    const ImportOutcome sp = MediaImporter::importOne(speechWav(), nullptr);
    p->insertMedia(1, sp.item);
    const QStringList speech = timeline_ops::addMedia(*p, sp.item.id, {}, p->timeline()->trackIds(TrackType::Audio)[0], 2 * S, 0);
    const int lines = w.generateSubtitles(whisperModel(), "en", speech);
    ASSERT_GE(lines, 3);
    const Track* subs = nullptr;
    for (const Track& t : p->timeline()->tracks())
        if (t.name == "Subtitles")
            subs = &t;
    ASSERT_TRUE(subs);
    EXPECT_EQ(subs->clips.size(), lines);
    EXPECT_GE(subs->clips.first().start, 2 * S - S / 2) << "times follow the clip position";
    const QString srt = QDir(dir.path()).filePath("subs.srt");
    ASSERT_TRUE(w.exportSubtitles(srt));
    QFile f(srt);
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QString content = QString::fromUtf8(f.readAll());
    EXPECT_TRUE(content.contains("-->"));
    EXPECT_TRUE(content.contains("fox", Qt::CaseInsensitive));
    f.close();
    EXPECT_EQ(w.importSubtitles(srt), lines);

    // Cut-out of a library photo, imported as a new transparent PNG.
    const ImportOutcome photo = MediaImporter::importOne(test::media().png, nullptr);
    p->insertMedia(2, photo.item);
    const int mediaBefore = p->mediaCount();
    EXPECT_EQ(w.removeBackgrounds({photo.item.id}, u2netModel()), 1);
    EXPECT_EQ(p->mediaCount(), mediaBefore + 1);
    const MediaItem& cut = p->media().last();
    EXPECT_TRUE(cut.path.endsWith("(cut-out).png"));
    EXPECT_TRUE(QImage(cut.path).hasAlphaChannel());
    QFile::remove(cut.path); // keep the Projects folder clean
}
