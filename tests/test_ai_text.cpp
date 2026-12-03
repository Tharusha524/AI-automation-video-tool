// Text front-ends of the optional AI models, checked against the reference
// files that come with the models (made with the original Python tokenizers).
#include "TextTokenizers.h"

#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QFileInfo>

#include <gtest/gtest.h>

using namespace mf;

namespace {
QString modelsDir()
{
    const QString env = qEnvironmentVariable("MF_AI_MODELS");
    return env.isEmpty() ? QStringLiteral("D:/devtools/models") : env;
}

QVector<QStringList> readTsv(const QString& path)
{
    QVector<QStringList> rows;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return rows;
    for (const QByteArray& line : f.readAll().split('\n')) {
        QString s = QString::fromUtf8(line);
        if (s.endsWith(QLatin1Char('\r')))
            s.chop(1);
        if (s.isEmpty())
            continue;
        QStringList cols = s.split(QLatin1Char('\t'));
        for (QString& c : cols) // the reference files escape tabs and line breaks
            c.replace(QLatin1String("\\t"), QLatin1String("\t")).replace(QLatin1String("\\n"), QLatin1String("\n"));
        rows.push_back(cols);
    }
    return rows;
}

QString idsText(const QVector<qint64>& ids)
{
    QStringList s;
    for (qint64 i : ids)
        s << QString::number(i);
    return s.join(QLatin1Char(' '));
}
} // namespace

TEST(AiText, TranslationTokenizerMatchesTheReference)
{
    const QString dir = QDir(modelsDir()).filePath("m2m100");
    if (!QFileInfo::exists(QDir(dir).filePath("tokenizer_test.tsv")))
        GTEST_SKIP() << "translation model not installed";
    SentencePieceBpe sp;
    QString error;
    ASSERT_TRUE(sp.load(QDir(dir).filePath("tokenizer.tsv"), &error)) << error.toStdString();
    EXPECT_EQ(sp.languageId("en"), 128022);
    EXPECT_EQ(sp.languageId("si"), 128079);
    EXPECT_EQ(sp.eos(), 2);
    const auto rows = readTsv(QDir(dir).filePath("tokenizer_test.tsv"));
    ASSERT_GE(rows.size(), 10);
    for (const QStringList& r : rows) {
        ASSERT_EQ(r.size(), 2);
        const QString text = r[0];
        EXPECT_EQ(idsText(sp.encode(text)).toStdString(), r[1].toStdString()) << text.toStdString();
    }
    // Decoding gives the text back (normalised).
    EXPECT_EQ(sp.decode(sp.encode("Hello everyone, today we are editing a video!")),
              QStringLiteral("Hello everyone, today we are editing a video!"));
    EXPECT_EQ(sp.decode(sp.encode(QStringLiteral("අද අපි ශ්‍රී ලංකාවේ"))), QStringLiteral("අද අපි ශ්‍රී ලංකාවේ"));
    EXPECT_EQ(sp.decode({128079, 46032, 15664, 6787, 56504, 5, 2}), QStringLiteral("බලන්න ස්තුතියි."));
}

TEST(AiText, SinhalaVoiceLettersMatchTheReference)
{
    for (const char* voice : {"voice-si-roshan", "voice-si-sanuki"}) {
        const QString dir = QDir(modelsDir()).filePath(voice);
        if (!QFileInfo::exists(QDir(dir).filePath("tokens_test.tsv")))
            GTEST_SKIP() << "Sinhala voices not installed";
        VitsVoice v;
        QString error;
        ASSERT_TRUE(v.load(QDir(dir).filePath("voice.json"), &error)) << error.toStdString();
        EXPECT_EQ(v.sampleRate(), 22050);
        EXPECT_EQ(v.language(), QStringLiteral("si"));
        const auto rows = readTsv(QDir(dir).filePath("tokens_test.tsv"));
        ASSERT_GE(rows.size(), 5);
        for (const QStringList& r : rows) {
            ASSERT_EQ(r.size(), 3);
            EXPECT_EQ(v.romanize(r[0]), r[1]) << voice << ": " << r[0].toStdString();
            EXPECT_EQ(idsText(v.ids(r[0])), r[2]) << voice << ": " << r[0].toStdString();
        }
    }
}

TEST(AiText, SentencesForSpeech)
{
    const QStringList s = VitsVoice::sentences(QStringLiteral("ආයුබෝවන්. අද අපි ලස්සන වීඩියෝවක් හදනවා!\nඔබට ස්තුතියි?  "));
    ASSERT_EQ(s.size(), 3);
    EXPECT_EQ(s[0], QStringLiteral("ආයුබෝවන්."));
    EXPECT_EQ(s[2], QStringLiteral("ඔබට ස්තුතියි?"));
    QString longText;
    for (int i = 0; i < 30; ++i)
        longText += QStringLiteral("අද අපි ලස්සන, ");
    for (const QString& part : VitsVoice::sentences(longText))
        EXPECT_LE(part.size(), 230);
}

// ---------------------------------------------------------------- with the plugin
#include "AiService.h"
#include "AppSettings.h"
#include "MainWindow.h"
#include "Project.h"
#include "PortraitAnimator.h"
#include <iostream>
#include "UndoStack.h"

#include <QTemporaryDir>

#include <cmath>
#include <iostream>

namespace {
constexpr Flicks kS = kFlicksPerSecond;

double rms(const std::vector<float>& s)
{
    double acc = 0;
    for (float v : s)
        acc += double(v) * v;
    return s.empty() ? 0 : std::sqrt(acc / double(s.size()));
}

double wavSeconds(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray d = f.readAll();
    if (d.size() < 44)
        return 0;
    const quint32 rate = *reinterpret_cast<const quint32*>(d.constData() + 24);
    const quint16 block = *reinterpret_cast<const quint16*>(d.constData() + 32);
    return double(d.size() - 44) / block / rate;
}
} // namespace

TEST(AiPlugin, TranslatesEnglishToSinhala)
{
    AiService ai;
    const QString dir = QDir(modelsDir()).filePath("m2m100");
    if (!ai.supportsTranslation() || !QFileInfo::exists(QDir(dir).filePath("decoder.onnx")))
        GTEST_SKIP() << "AI plugin or translation model not available";
    EXPECT_TRUE(ai.translationLanguages(dir).contains("si"));
    QElapsedTimer timer;
    timer.start();
    const AiService::Translation t =
        ai.translate(dir, {"Hello everyone, today we are editing a video!", "  ", "Thank you for watching."}, "en", "si");
    ASSERT_TRUE(t.ok) << t.error.toStdString();
    ASSERT_EQ(t.lines.size(), 3);
    // Same as the reference run of the same ONNX files in Python.
    EXPECT_EQ(t.lines[0].toStdString(), QStringLiteral("අද අපි හැමෝටම සුබ වීඩියෝ එකක් හදනවා!").toStdString());
    EXPECT_TRUE(t.lines[1].isEmpty());
    EXPECT_EQ(t.lines[2].toStdString(), QStringLiteral("බලන්න ස්තුතියි.").toStdString());
    std::cout << "[ perf ] 3 lines en->si in " << timer.elapsed() << " ms (model load included)" << std::endl;
    // And back to English.
    const AiService::Translation back = ai.translate(dir, {QStringLiteral("බලන්න ස්තුතියි.")}, "si", "en");
    ASSERT_TRUE(back.ok) << back.error.toStdString();
    EXPECT_TRUE(back.lines[0].contains("thank", Qt::CaseInsensitive)) << back.lines[0].toStdString();
    // Unknown language: explained, not crashed.
    EXPECT_FALSE(ai.translate(dir, {"x"}, "en", "xx").ok);
}

TEST(AiPlugin, SpeaksSinhala)
{
    AiService ai;
    const QString dir = QDir(modelsDir()).filePath("voice-si-roshan");
    if (!ai.supportsSpeech() || !QFileInfo::exists(QDir(dir).filePath("model.onnx")))
        GTEST_SKIP() << "AI plugin or Sinhala voice not available";
    const QString text = QStringLiteral("ආයුබෝවන්. අද අපි ලස්සන වීඩියෝවක් හදනවා.");
    QElapsedTimer timer;
    timer.start();
    const AiService::Speech sp = ai.speak(dir, text, 1.0);
    ASSERT_TRUE(sp.ok) << sp.error.toStdString();
    const double secs = double(sp.samples.size()) / sp.sampleRate;
    std::cout << "[ perf ] " << secs << " s of speech in " << timer.elapsed() << " ms" << std::endl;
    EXPECT_EQ(sp.sampleRate, 22050);
    ASSERT_EQ(sp.lines.size(), 2);
    EXPECT_GT(rms(sp.samples), 0.03) << "audible speech";
    // About as long as the original PyTorch model reading the same sentence.
    const double ref = wavSeconds("D:/devtools/tts/dialog/Roshan_1.wav");
    if (ref > 0)
        EXPECT_NEAR(secs, ref + 0.35, ref * 0.3) << "reference " << ref << " s";
    // Faster speed = shorter audio (the voice varies its timing a little each
    // time, so compare clearly different speeds).
    const AiService::Speech fast = ai.speak(dir, text, 1.8);
    ASSERT_TRUE(fast.ok);
    EXPECT_LT(double(fast.samples.size()), sp.samples.size() * 0.85);
    // Nothing sayable (other scripts, emoji): a clear message.
    const AiService::Speech none = ai.speak(dir, QStringLiteral(u"日本語 \U0001F600"), 1.0);
    EXPECT_FALSE(none.ok);
    EXPECT_FALSE(none.error.isEmpty());
}

TEST(MainWindow, TranslateSubtitlesAndVoiceOverThroughTheApp)
{
    const QString mt = QDir(modelsDir()).filePath("m2m100"), voice = QDir(modelsDir()).filePath("voice-si-sanuki");
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().supportsTranslation() || !QFileInfo::exists(QDir(mt).filePath("decoder.onnx")) ||
        !QFileInfo::exists(QDir(voice).filePath("model.onnx")))
        GTEST_SKIP() << "AI plugin or models not available";
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Tr.mfproj")));
    Project* p = w.project();
    const QString srt = QDir(dir.path()).filePath("en.srt");
    QFile f(srt);
    ASSERT_TRUE(f.open(QIODevice::WriteOnly));
    f.write("1\n00:00:01,000 --> 00:00:03,000\nThank you for watching.\n\n"
            "2\n00:00:03,500 --> 00:00:05,000\nHello everyone, today we are editing a video!\n");
    f.close();
    ASSERT_EQ(w.importSubtitles(srt), 2);
    const int undoBefore = p->undoStack()->count();
    ASSERT_EQ(w.translateSubtitles(mt, "en", "si", true), 2);
    EXPECT_EQ(p->undoStack()->count(), undoBefore + 1) << "one undo step";
    const Track* orig = nullptr;
    const Track* si = nullptr;
    for (const Track& t : p->timeline()->tracks()) {
        if (t.name == "Subtitles")
            orig = &t;
        if (t.name.contains("Sinhala"))
            si = &t;
    }
    ASSERT_TRUE(orig && si);
    EXPECT_TRUE(orig->hidden);
    ASSERT_EQ(si->clips.size(), 2);
    EXPECT_EQ(si->clips[0].start, orig->clips[0].start);
    EXPECT_EQ(si->clips[1].duration, orig->clips[1].duration);
    EXPECT_EQ(TextStyle::fromJson(si->clips[0].content).text.toStdString(),
              QStringLiteral("බලන්න ස්තුතියි.").toStdString());
    EXPECT_TRUE(si->clips[0].content.value(kSubtitleKey).toBool()) << "still exported as subtitles";
    p->undoStack()->undo();
    for (const Track& t : p->timeline()->tracks())
        EXPECT_FALSE(t.name.contains("Sinhala"));

    // Voice-over at 2 s with timed subtitles.
    const QString id = w.addVoiceOver(voice, QStringLiteral("ආයුබෝවන්. ඔබට ස්තුතියි!"), 1.0, 2 * kS, true);
    ASSERT_FALSE(id.isEmpty());
    QString trackId;
    const Clip* c = p->timeline()->findClip(id, &trackId);
    ASSERT_TRUE(c);
    EXPECT_EQ(p->timeline()->track(trackId)->type, TrackType::Audio);
    EXPECT_EQ(c->start, 2 * kS);
    EXPECT_GT(c->duration, kS);
    const MediaItem* m = p->findMedia(c->mediaId);
    ASSERT_TRUE(m);
    EXPECT_TRUE(m->info.hasAudio);
    int voiceSubs = 0;
    for (const Track& t : p->timeline()->tracks())
        for (const Clip& s : t.clips)
            if (s.kind == ClipKind::Text && s.start >= 2 * kS && s.end() <= c->end() + kS / 10 &&
                QStringList{QStringLiteral(u"ආයුබෝවන්."),
                            QStringLiteral(u"ඔබට ස්තුතියි!")}
                    .contains(TextStyle::fromJson(s.content).text)) // the voice-over's two sentences
                ++voiceSubs;
    EXPECT_EQ(voiceSubs, 2);
}

// ---------------------------------------------------------------- video background removal
#include "FrameWriter.h"
#include "MediaImporter.h"
#include "TestMedia.h"
#include "TimelineCommands.h"
#include "VideoDecoder.h"

#include <QPainter>
#include <QProcess>

namespace {
// A bright square on a dark background: an obvious subject for the matte model.
QString subjectVideo()
{
    const QString f = QDir(test::media().dir).filePath("subject_square.mp4");
    if (!QFileInfo::exists(f)) {
        QProcess p;
        p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
                {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "color=c=0x303030:s=320x240:r=25:d=2",
                 "-vf", "drawbox=x=110:y=70:w=100:h=100:color=0xffcc00:t=fill,format=yuv420p", "-c:v", "libopenh264",
                 "-b:v", "600k", f});
        p.waitForFinished(60000);
    }
    return f;
}
} // namespace

TEST(FrameWriter, TransparentProResRoundTrip)
{
    QTemporaryDir dir;
    const QString path = QDir(dir.path()).filePath("alpha.mov");
    FrameWriter w;
    QString err;
    ASSERT_TRUE(w.open(path, QSize(64, 48), {25, 1}, true, &err)) << err.toStdString();
    for (int i = 0; i < 5; ++i) {
        QImage img(64, 48, QImage::Format_ARGB32);
        img.fill(Qt::transparent);
        QPainter(&img).fillRect(16, 12, 32, 24, QColor(255, 0, 0));
        ASSERT_TRUE(w.write(img, &err)) << err.toStdString();
    }
    ASSERT_TRUE(w.finish(&err)) << err.toStdString();
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(path, 1, &err)) << err.toStdString();
    const QImage f = dec.frameAt(kS / 10, QSize(64, 48)).convertToFormat(QImage::Format_ARGB32);
    ASSERT_FALSE(f.isNull());
    EXPECT_GT(qAlpha(f.pixel(32, 24)), 240) << "the subject stays opaque";
    EXPECT_GT(qRed(f.pixel(32, 24)), 230);
    EXPECT_LT(qAlpha(f.pixel(2, 2)), 15) << "the background is transparent";
    // An unfinished file is removed.
    {
        FrameWriter tmp;
        ASSERT_TRUE(tmp.open(QDir(dir.path()).filePath("tmp.mov"), QSize(32, 32), {25, 1}, true, &err));
    }
    EXPECT_FALSE(QFileInfo::exists(QDir(dir.path()).filePath("tmp.mov")));
}

TEST(MainWindow, RemovesTheBackgroundOfAVideoClipInTheBackground)
{
    const QString model = QDir(modelsDir()).filePath("u2net/model.onnx");
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().available() || !QFileInfo::exists(model))
        GTEST_SKIP() << "AI plugin or U2-Net model not available";
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Matte.mfproj")));
    Project* p = w.project();
    const ImportOutcome v = MediaImporter::importOne(subjectVideo(), nullptr);
    ASSERT_TRUE(v.error.isEmpty()) << v.error.toStdString();
    p->insertMedia(0, v.item);
    const QStringList ids = timeline_ops::addMedia(*p, v.item.id, p->timeline()->trackIds(TrackType::Video)[0], {}, 0, 0);
    ASSERT_EQ(ids.size(), 1);
    // Use 0.4 s from the middle of the video (10 frames), with a keyframe.
    timeline_ops::updateClip(*p, ids[0], [](Clip& c) {
        c.sourceIn = kS / 2;
        c.duration = kS * 2 / 5;
        c.props[prop::Opacity].setKey(kS / 2 + kS / 5, 50);
    }, "setup");
    const Flicks keyBefore = p->timeline()->findClip(ids[0])->props.value(prop::Opacity).keys[0].time;

    // Cancel: nothing changes, no file left.
    ASSERT_TRUE(w.removeVideoBackground(ids[0], model));
    EXPECT_TRUE(w.videoMatteRunning());
    w.cancelVideoMatte();
    ASSERT_TRUE(w.waitForVideoMatte(60000));
    EXPECT_EQ(p->timeline()->findClip(ids[0])->mediaId, v.item.id);

    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(w.removeVideoBackground(ids[0], model));
    ASSERT_TRUE(w.waitForVideoMatte(240000)) << "the job finishes";
    std::cout << "[ perf ] 10 frames cut out in " << t.elapsed() << " ms" << std::endl;
    const Clip* c = p->timeline()->findClip(ids[0]);
    ASSERT_NE(c->mediaId, v.item.id) << "the clip now uses the cut-out";
    const MediaItem* m = p->findMedia(c->mediaId);
    ASSERT_TRUE(m);
    EXPECT_TRUE(m->path.endsWith(".mov"));
    EXPECT_EQ(c->sourceIn, 0) << "the cut-out starts at the clip's first frame";
    EXPECT_EQ(c->props.value(prop::Opacity).keys[0].time, keyBefore - kS / 2) << "animation stays in place";
    // The square stays, the background goes.
    VideoDecoder dec;
    QString err;
    ASSERT_TRUE(dec.open(m->path, 1, &err)) << err.toStdString();
    const QImage f = dec.frameAt(kS / 10, QSize(320, 240)).convertToFormat(QImage::Format_ARGB32);
    ASSERT_FALSE(f.isNull());
    EXPECT_GT(qAlpha(f.pixel(160, 120)), 200) << "subject kept";
    EXPECT_LT(qAlpha(f.pixel(10, 10)), 60) << "background removed";
    // Undo puts the original back.
    p->undoStack()->undo();
    EXPECT_EQ(p->timeline()->findClip(ids[0])->mediaId, v.item.id);
}

TEST(AiPlugin, WarmUpMakesTheFirstUseQuick)
{
    AiService ai;
    const QString dir = QDir(modelsDir()).filePath("m2m100");
    if (!ai.supportsTranslation() || !QFileInfo::exists(QDir(dir).filePath("decoder.onnx")))
        GTEST_SKIP() << "AI plugin or translation model not available";
    ai.releaseModels();
    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(ai.translate(dir, {"Thank you for watching."}, "en", "si").ok);
    const qint64 cold = t.elapsed();
    ai.releaseModels();
    ai.warmUp("translate", QDir(dir).filePath("encoder.onnx")).waitForFinished(); // (in the app: while the dialog is open)
    t.restart();
    ASSERT_TRUE(ai.translate(dir, {"Thank you for watching."}, "en", "si").ok);
    const qint64 warm = t.elapsed();
    std::cout << "[ perf ] first translation: cold " << cold << " ms, after warm-up " << warm << " ms" << std::endl;
    EXPECT_LT(warm * 2, cold);
    // Every kind of model can be warmed without errors (missing files are ignored).
    for (const char* task : {"understand", "faces", "people", "matte", "voice", "subtitles"})
        ai.warmUp(task, QStringLiteral("D:/no/such/model.onnx")).waitForFinished();
    ai.releaseModels();
}

TEST(AiPlugin, ModelsFromTheAiPackAreSetUp)
{
    QTemporaryDir pack;
    // A pack layout: <folder>/<model folder>/<file> (dummy files > 100 KB).
    auto put = [&](const QString& rel) {
        QDir().mkpath(QFileInfo(QDir(pack.path()).filePath(rel)).absolutePath());
        QFile f(QDir(pack.path()).filePath(rel));
        f.open(QIODevice::WriteOnly);
        f.write(QByteArray(200 * 1024, 'x'));
    };
    put("u2netp/model.onnx");
    put("yunet/face_detection_yunet_2023mar.onnx");
    put("whisper-sinhala/model.bin"); // licence unknown: never set up automatically
    put("clip/vision_model_quantized.onnx");
    // The Brain and Extra packs.
    put("qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    put("liveportrait/warping_spade.onnx");
    put("whisper-large-turbo/model.bin");
    const QHash<QString, QString> found = findAiModels(pack.path());
    for (const char* id : {"qwen3.5-4b", "liveportrait", "whisper-large-turbo"})
        EXPECT_TRUE(found.contains(id)) << id << " is found where its pack puts it";
    AppSettings& s = *AppSettings::global();
    const QString keepClip = QDir(pack.path()).filePath("my-own-clip.onnx");
    {
        QFile f(keepClip);
        f.open(QIODevice::WriteOnly);
        f.write("x");
    }
    const QString before[4] = {s.aiModelPath("u2netp"), s.aiModelPath("yunet"), s.aiModelPath("whisper-sinhala"),
                               s.aiModelPath("clip")};
    s.setAiModelPath("u2netp", {});
    s.setAiModelPath("yunet", "D:/gone/face.onnx"); // configured but missing: replaced
    s.setAiModelPath("whisper-sinhala", {});
    s.setAiModelPath("clip", keepClip); // the user's choice: kept
    const QStringList set = autoConfigureModels(s, {pack.path()});
    EXPECT_TRUE(set.contains("u2netp"));
    EXPECT_TRUE(set.contains("yunet"));
    EXPECT_FALSE(set.contains("whisper-sinhala")) << "not commercially usable: left alone";
    EXPECT_FALSE(set.contains("clip"));
    EXPECT_EQ(s.aiModelPath("clip"), keepClip);
    EXPECT_TRUE(s.aiModelPath("u2netp").endsWith("u2netp/model.onnx"));
    s.setAiModelPath("u2netp", before[0]);
    s.setAiModelPath("yunet", before[1]);
    s.setAiModelPath("whisper-sinhala", before[2]);
    s.setAiModelPath("clip", before[3]);
}

// The real packs, installed into a folder (MF_AI_PACK_DIR): every model in
// them is found.
TEST(AiPlugin, InstalledPacksAreFound)
{
    const QString dir = qEnvironmentVariable("MF_AI_PACK_DIR");
    if (dir.isEmpty())
        GTEST_SKIP() << "set MF_AI_PACK_DIR to a folder the AI packs were installed into";
    const QHash<QString, QString> found = findAiModels(dir);
    for (auto it = found.cbegin(); it != found.cend(); ++it)
        std::cout << "[ info ] " << it.key().toStdString() << ": " << it.value().toStdString() << std::endl;
    for (const char* id : {"whisper-small", "whisper-large-turbo", "u2net", "u2netp", "clip", "yunet", "pphumanseg",
                           "qwen3.5-4b", "liveportrait", "depth-anything-v2-small"})
        EXPECT_TRUE(found.contains(id)) << id;
    for (const QString& f : portraitModelFiles())
        EXPECT_TRUE(QFileInfo::exists(QDir(dir).filePath("liveportrait/" + f))) << f.toStdString();
}
