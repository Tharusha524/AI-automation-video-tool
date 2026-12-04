// Auto Edit: speech-aware cutting, captions, and the step-by-step show with many clips.
#include "AiService.h"
#include "AppSettings.h"
#include "ClipAnalysis.h"
#include "Compositor.h"
#include "RenderContext.h"
#include "AutoEditShow.h"
#include "LayerContent.h"
#include "MainWindow.h"
#include "MediaLibraryPanel.h"
#include "Project.h"
#include "SpeechCuts.h"
#include "TalkEdit.h"
#include "EditWishes.h"
#include "Brain.h"
#include "UndoStack.h"
#include "Subtitles.h"
#include "TemplateEngine.h"
#include "TemplateWizard.h"
#include "TestMedia.h"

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
Flicks ms(int v) { return Flicks(v) * S / 1000; }

// "Hello there. How are you today?"  (two sentences, a pause between them)
SpeechWords sampleWords()
{
    return {{ms(500), ms(800), "Hello"}, {ms(850), ms(1200), "there."},
            {ms(1900), ms(2050), "How"}, {ms(2250), ms(2400), "are"}, {ms(2450), ms(2550), "you"},
            {ms(2600), ms(3100), "today?"}};
}

// Real speech (Windows System.Speech) on a test picture: 0-? s.
QString speechVideo()
{
    const QString f = QDir(test::media().dir).filePath("speech_clip.mp4");
    if (QFileInfo::exists(f))
        return f;
    const QString wav = QDir(test::media().dir).filePath("speech_auto_edit.wav");
    if (!QFileInfo::exists(wav)) {
        const QString script = QStringLiteral("Add-Type -AssemblyName System.Speech; "
                                              "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer; "
                                              "$s.Rate = 0; $s.SetOutputToWaveFile('%1'); "
                                              "$s.Speak('Hello and welcome to our holiday. We spent a week by the sea. "
                                              "The weather was wonderful every single day. Thank you for watching.'); $s.Dispose()")
                                   .arg(QDir::toNativeSeparators(wav));
        QProcess p;
        p.start(QStringLiteral("powershell.exe"), {"-NoProfile", "-NonInteractive", "-Command", script});
        p.waitForFinished(60000);
    }
    QProcess p;
    p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
            {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i", "testsrc2=s=480x270:r=25:d=12", "-i", wav,
             "-filter_complex", "[1]apad=whole_dur=12[a]", "-map", "0:v", "-map", "[a]", "-t", "12",
             "-c:v", "libopenh264", "-b:v", "1200k", "-c:a", "aac", "-ar", "48000", f});
    p.waitForFinished(120000);
    return f;
}

QString whisperModel()
{
    const QString m = QStringLiteral("D:/devtools/models/whisper-small/model.bin");
    return QFileInfo::exists(m) ? m : QString();
}
} // namespace

// ---------------------------------------------------------------- speech rules (pure)
TEST(SpeechCuts, NeverInsideAWord)
{
    const SpeechWords w = sampleWords();
    EXPECT_EQ(cutPenalty(w, ms(100)), 0) << "before all speech";
    EXPECT_EQ(cutPenalty(w, ms(3600)), 0) << "after all speech";
    EXPECT_EQ(cutPenalty(w, ms(1550)), 0) << "the pause after a sentence";
    EXPECT_GE(cutPenalty(w, ms(1000)), 0.9) << "the middle of \"there\"";
    EXPECT_GE(cutPenalty(w, ms(1230)), 0.5) << "too close to a word (timings are not exact)";
    EXPECT_GT(cutPenalty(w, ms(2150)), 0) << "between two words of one phrase";
    EXPECT_LT(cutPenalty(w, ms(2150)), 0.5);
}

TEST(SpeechCuts, PartMovesToThePauses)
{
    const SpeechWords w = sampleWords();
    // A 2 s part wanted at 1.0 s would cut "there" and "today?": it moves.
    const SpeechWindow win = speechAwareStart(w, nullptr, ms(1000), 2 * S, 10 * S);
    EXPECT_LT(win.penalty, 0.5) << "both ends in pauses";
    EXPECT_LT(cutPenalty(w, win.start), 0.5);
    EXPECT_LT(cutPenalty(w, win.start + 2 * S), 0.5);
    // No speech: the wanted start stays.
    EXPECT_EQ(speechAwareStart({}, nullptr, ms(1000), 2 * S, 10 * S).start, ms(1000));
}

TEST(SpeechCuts, CaptionLinesAreShortAndDoNotOverlap)
{
    const QVector<SubtitleSegment> lines = captionLines(sampleWords(), 32);
    ASSERT_EQ(lines.size(), 2) << "one line per sentence";
    EXPECT_EQ(lines[0].text, "Hello there.");
    EXPECT_EQ(lines[1].text, "How are you today?");
    EXPECT_LE(lines[0].end, lines[1].start);
    EXPECT_GE(lines[0].end - lines[0].start, ms(700));
    // A long run of words breaks at maxChars.
    SpeechWords many;
    for (int i = 0; i < 20; ++i)
        many.push_back({ms(300 * i), ms(300 * i + 250), QStringLiteral("word%1").arg(i)});
    for (const SubtitleSegment& s : captionLines(many, 24))
        EXPECT_LE(s.text.size(), 24);
}

TEST(SpeechCuts, WordsFromWhisperPieces)
{
    const QVector<SubtitleSegment> seg = {{ms(0), ms(300), " Hello"}, {ms(300), ms(350), ","},
                                          {ms(400), ms(700), " [MUSIC]"}, {ms(800), ms(1100), " world."}};
    const SpeechWords w = wordsFromSegments(seg);
    ASSERT_EQ(w.size(), 2);
    EXPECT_EQ(w[0].text, "Hello,");
    EXPECT_EQ(w[1].text, "world.");
    EXPECT_EQ(speechFromJson(speechToJson(w)).size(), 2);
}

// ---------------------------------------------------------------- engine
TEST(SpeechCuts, GeneratedVideoKeepsSpeechAndCutsInPauses)
{
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    QTemporaryDir dir;
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Speech.mfproj")));
    const QString video = speechVideo();
    ASSERT_TRUE(QFileInfo::exists(video));
    TemplateDef tpl;
    for (const TemplateDef& t : loadTemplates({}))
        if (t.id == "event-slideshow")
            tpl = t;
    ASSERT_FALSE(tpl.id.isEmpty());
    // Sentences of 5 words (0.32 s each, 0.08 s apart) with 0.6 s pauses (made up, known).
    SpeechWords words;
    Flicks at = ms(300);
    for (int i = 0; i < 25; ++i) {
        words.push_back({at, at + ms(320), (i % 5 == 4) ? QStringLiteral("end.") : QStringLiteral("word")});
        at += ms(320) + (i % 5 == 4 ? ms(600) : ms(80));
    }
    TemplateRequest req;
    req.tpl = tpl;
    req.fileLists["photos"] = {video};
    req.texts["title"] = req.texts["details"] = req.texts["closing"] = QString();
    req.speech[video] = words;
    req.keepSound = {video};
    req.newProject = false;
    req.beatSync = false;
    req.canvas = QSize(640, 360);
    ASSERT_TRUE(w.createFromTemplate(req));
    const Clip* pic = nullptr;
    const Clip* sound = nullptr;
    for (const Track& t : w.project()->timeline()->tracks())
        for (const Clip& c : t.clips)
            if (c.kind == ClipKind::Media && w.project()->findMedia(c.mediaId)->path == video)
                (t.type == TrackType::Video ? pic : sound) = &c;
    ASSERT_TRUE(pic);
    ASSERT_TRUE(sound) << "the clip's own sound is kept";
    EXPECT_EQ(sound->linkId, pic->linkId);
    EXPECT_FALSE(pic->linkId.isEmpty());
    EXPECT_LT(cutPenalty(words, pic->sourceIn), 0.5) << "starts in a pause";
    EXPECT_LT(cutPenalty(words, pic->sourceIn + pic->sourceSpan()), 0.5) << "ends in a pause";
}

// ---------------------------------------------------------------- the whole Auto Edit with real speech
TEST(MainWindow, AutoEditKeepsSpeechAndAddsCaptions)
{
    const QString model = whisperModel();
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (model.isEmpty() || !w.ai().available())
        GTEST_SKIP() << "AI plugin or Whisper model not available";
    const QString before = AppSettings::global()->aiModelPath("whisper-small");
    AppSettings::global()->setAiModelPath("whisper-small", model);
    const QString video = speechVideo();
    QTemporaryDir dir;
    const QString photo = QDir(dir.path()).filePath("photo.png");
    QImage img(640, 360, QImage::Format_RGB32);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            img.setPixel(x, y, qRgb((x * 7 + y * 3) % 256, (x * 2 + y * 5) % 256, (x + y) % 256));
    ASSERT_TRUE(img.save(photo));
    AutoEditRequest r;
    r.files = {video, photo};
    r.format = 1;
    r.speech = r.captions = true;
    r.showEditing = false;
    QElapsedTimer t;
    t.start();
    const bool ok = w.autoEdit(r);
    const qint64 first = t.elapsed();
    AppSettings::global()->setAiModelPath("whisper-small", before);
    ASSERT_TRUE(ok);
    Project* p = w.project();
    QStringList captions;
    const Clip* pic = nullptr;
    bool sound = false;
    for (const Track& tr : p->timeline()->tracks())
        for (const Clip& c : tr.clips) {
            if (c.kind == ClipKind::Text && c.content.contains(QLatin1String(kSubtitleKey)))
                captions << TextStyle::fromJson(c.content).text;
            if (c.kind == ClipKind::Media && p->findMedia(c.mediaId)->path == video)
                (tr.type == TrackType::Video ? (void)(pic = &c) : (void)(sound = true));
        }
    std::cout << "[ info ] Auto Edit with speech: " << first << " ms; captions: " << captions.join(" | ").toStdString() << std::endl;
    ASSERT_TRUE(pic);
    EXPECT_TRUE(sound) << "the voice is kept";
    ASSERT_FALSE(captions.isEmpty()) << "captions from the speech";
    for (const QString& c : captions)
        EXPECT_LE(c.size(), 40) << "short caption lines";
    // Cut in the pauses between sentences: the captions are whole sentences.
    const QString all = captions.join(' ').trimmed();
    EXPECT_TRUE(all.front().isUpper()) << all.toStdString();
    EXPECT_TRUE(QStringLiteral(".!?").contains(all.back())) << all.toStdString();
    // The cut points are not inside words (by the words Whisper found).
    const QHash<QString, SpeechWords> heard = [&] {
        AppSettings::global()->setAiModelPath("whisper-small", model);
        bool cancelled = false;
        QElapsedTimer t2;
        t2.start();
        const auto h = w.listenToClips({pic->mediaId}, &cancelled);
        EXPECT_LT(t2.elapsed(), 1000) << "the second time comes from the cache";
        AppSettings::global()->setAiModelPath("whisper-small", before);
        return h;
    }();
    ASSERT_TRUE(heard.contains(pic->mediaId));
    const SpeechWords& words = heard.value(pic->mediaId);
    EXPECT_LT(cutPenalty(words, pic->sourceIn), 0.5) << "starts in a pause";
    EXPECT_LT(cutPenalty(words, pic->sourceIn + pic->sourceSpan()), 0.5) << "ends in a pause";
    QFile::remove(p->filePath());
}

// ---------------------------------------------------------------- many clips in the show
TEST(MainWindow, AutoEditShowsEveryClipWithManyClips)
{
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    w.resize(1400, 900);
    w.show();
    w.setAutoEditShowForTests(1000.0);
    QTemporaryDir dir;
    const QStringList files = test::makeBulkSet(dir.path(), 25);
    AutoEditRequest r;
    r.files = files;
    r.format = 1;
    r.speech = r.captions = false;
    ASSERT_TRUE(w.autoEdit(r));
    const QVector<Track> finished = w.project()->timeline()->tracks();
    int clips = 0;
    for (const Track& t : finished)
        if (t.type == TrackType::Video)
            for (const Clip& c : t.clips)
                clips += c.kind == ClipKind::Media;
    EXPECT_EQ(clips, 25);
    const QVector<EditAction> steps = replayEdit(finished, *w.project(), 0);
    int clipSteps = 0;
    for (const EditAction& a : steps)
        clipSteps += a.kind == EditAction::Kind::Clip;
    EXPECT_EQ(clipSteps, 25) << "every clip has its own step";
    EXPECT_GE(w.lastAutoEditShowSteps(), 25 + 25 + 2);
    // The cursor can start from each clip's own tile (scrolled into view).
    MediaLibraryPanel* lib = w.library();
    for (const Clip& c : finished.first().clips) {
        if (c.kind != ClipKind::Media)
            continue;
        const QRect tile = lib->itemRect(c.mediaId);
        EXPECT_FALSE(tile.isEmpty());
        EXPECT_TRUE(lib->rect().contains(tile.center()));
    }
    // The show ended on the finished edit.
    w.project()->undoStack()->undo();
    w.project()->undoStack()->redo();
    EXPECT_EQ(w.project()->timeline()->tracks(), finished);
    QFile::remove(w.project()->filePath());
}

TEST(SpeechCuts, PausesComeFromTheSound)
{
    // 0.5 s tone, 0.4 s silence, 0.5 s tone at 16 kHz.
    std::vector<float> audio;
    for (int i = 0; i < 8000; ++i)
        audio.push_back(0.3f * float(std::sin(i * 0.2)));
    audio.resize(audio.size() + 6400, 0.0f);
    for (int i = 0; i < 8000; ++i)
        audio.push_back(0.3f * float(std::sin(i * 0.2)));
    const auto quiet = quietParts(audio);
    ASSERT_EQ(quiet.size(), 1);
    EXPECT_NEAR(time::toSeconds(quiet[0].first), 0.5, 0.03);
    EXPECT_NEAR(time::toSeconds(quiet[0].second), 0.9, 0.03);
    // Whisper-like words that run into the pause get trimmed to it.
    SpeechWords w = {{ms(0), ms(700), "one."}, {ms(700), ms(1400), "two"}};
    alignWordsToPauses(w, quiet);
    EXPECT_NEAR(time::toSeconds(w[0].end), 0.5, 0.03);
    EXPECT_NEAR(time::toSeconds(w[1].start), 0.9, 0.03);
    EXPECT_EQ(cutPenalty(w, ms(700)), 0) << "the middle of the real pause";
}

// ---------------------------------------------------------------- talking videos (pure)
namespace {
// Words of the sentences: 0.3 s each, 0.08 s apart, 0.6 s pauses between sentences.
SpeechWords talkWords(const QStringList& sentences, Flicks at = ms(400))
{
    SpeechWords out;
    for (const QString& s : sentences) {
        for (const QString& w : s.split(' ', Qt::SkipEmptyParts)) {
            out.push_back({at, at + ms(300), w});
            at += ms(380);
        }
        at += ms(520);
    }
    return out;
}
} // namespace

TEST(TalkEdit, FindsFillerAndRepeats)
{
    const SpeechWords w = talkWords({"Okay.", "Hello and welcome to my review of this phone.", "I'm good.", "I'm good.",
                                     "The camera takes beautiful pictures at night.", "Um, yeah.", "Thank you for watching."});
    const QVector<TalkSentence> s = talkSentences(w);
    ASSERT_EQ(s.size(), 7);
    EXPECT_TRUE(s[0].filler);
    EXPECT_FALSE(s[1].filler);
    EXPECT_FALSE(s[2].repeat);
    EXPECT_TRUE(s[3].repeat);
    EXPECT_TRUE(s[5].filler);
    EXPECT_GT(s[4].score, s[2].score) << "a sentence that says something beats a short one";
    EXPECT_TRUE(isTalkingClip(w, w.last().end + S));
    EXPECT_FALSE(isTalkingClip(w.mid(0, 5), 30 * S));
}

TEST(TalkEdit, FullTalkLeavesOutOnlyFillerAndRepeats)
{
    const SpeechWords w = talkWords({"Okay.", "Hello and welcome to my review of this phone.", "I'm good.", "I'm good.",
                                     "The camera takes beautiful pictures at night.", "Um.", "Thank you for watching."});
    const TalkPlan p = planTalk(w, w.last().end + S, 0);
    EXPECT_EQ(p.sentences, 7);
    EXPECT_EQ(p.fillers, 2);
    EXPECT_EQ(p.repeats, 1);
    EXPECT_EQ(p.kept, 4);
    QString said;
    for (const TalkSegment& s : p.segments) {
        said += s.text + ' ';
        EXPECT_EQ(cutPenalty(w, s.from), 0) << "starts between sentences";
        EXPECT_EQ(cutPenalty(w, s.to), 0) << "ends between sentences";
    }
    EXPECT_EQ(said.trimmed().toStdString(), "Hello and welcome to my review of this phone. I'm good. The camera takes "
                                            "beautiful pictures at night. Thank you for watching.");
}

TEST(TalkEdit, ShortVersionKeepsTheBestInOrder)
{
    QStringList sentences{"Hello and welcome to this review of the new phone."};
    for (int i = 0; i < 20; ++i)
        sentences << (i % 3 == 0 ? QStringLiteral("So yeah.")
                                 : QStringLiteral("Number %1 shows battery charging speed and display brightness clearly.").arg(i));
    sentences << "Thank you very much for watching this video.";
    const SpeechWords w = talkWords(sentences);
    const Flicks target = 20 * S;
    const TalkPlan p = planTalk(w, w.last().end + S, target);
    EXPECT_LE(p.length, target + target / 10);
    EXPECT_GE(p.length, target / 2);
    ASSERT_GE(p.segments.size(), 2);
    EXPECT_TRUE(p.segments.first().text.startsWith("Hello")) << "the opening is kept";
    EXPECT_TRUE(p.segments.last().text.endsWith("watching this video.")) << "the ending is kept";
    for (int i = 1; i < p.segments.size(); ++i)
        EXPECT_GT(p.segments[i].from, p.segments[i - 1].to) << "original order";
    for (const TalkSegment& s : p.segments) {
        EXPECT_FALSE(s.text.contains("So yeah")) << "no filler";
        EXPECT_EQ(cutPenalty(w, s.from), 0);
        EXPECT_EQ(cutPenalty(w, s.to), 0);
    }
}

TEST(TalkEdit, CutsGoIntoTheRealSilences)
{
    // Whisper-like: the words touch each other, the sound has short breaths
    // a little after each sentence end.
    SpeechWords w;
    QuietParts breaths;
    Flicks at = ms(200);
    const QStringList sentences{"Okay.", "This new phone has a really bright display outside.", "Um.",
                                "The battery lasts two full days with normal use.", "Thanks."};
    for (const QString& sen : sentences) {
        for (const QString& word : sen.split(' ')) {
            w.push_back({at, at + ms(300), word});
            at += ms(300);
        }
        breaths.push_back({at + ms(60), at + ms(200)}); // the real pause, later than Whisper says
    }
    alignWordsToPauses(w, breaths);
    const TalkPlan p = planTalk(w, at + S, 0);
    ASSERT_EQ(p.segments.size(), 2) << "filler between the two sentences is cut out";
    auto inSilence = [&](Flicks t) {
        return std::any_of(breaths.begin(), breaths.end(), [&](const auto& q) { return t >= q.first && t <= q.second; });
    };
    for (const TalkSegment& s : p.segments) {
        EXPECT_TRUE(inSilence(s.from)) << time::toSeconds(s.from);
        EXPECT_TRUE(inSilence(s.to)) << time::toSeconds(s.to);
    }
}

// ---------------------------------------------------------------- big clips: keyframes only
TEST(Moments, BigClipsUseTheKeyframes)
{
    QTemporaryDir dir;
    const QString f = QDir(dir.path()).filePath("big.mp4");
    QProcess p;
    p.start(QStringLiteral(MF_TEST_FFMPEG_EXE), {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
                                                 "testsrc2=s=2560x1440:r=25:d=6", "-c:v", "libopenh264", "-g", "12",
                                                 "-b:v", "4000k", f});
    p.waitForFinished(120000);
    ASSERT_TRUE(QFileInfo::exists(f));
    const ClipAnalysis a = analyseClip(f, true);
    ASSERT_TRUE(a.valid);
    EXPECT_EQ(a.sampleRate, 2) << "keyframes every 0.48 s: two samples a second";
    EXPECT_GE(a.samples.size(), 11);
    EXPECT_LE(a.samples.size(), 13);
    EXPECT_GT(a.quality, 0.2);
}

// ---------------------------------------------------------------- talking video, end to end (real Whisper)
TEST(MainWindow, AutoEditTalkFollowsTheSentences)
{
    const QString model = whisperModel();
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (model.isEmpty() || !w.ai().available())
        GTEST_SKIP() << "AI plugin or Whisper model not available";
    const QString before = AppSettings::global()->aiModelPath("whisper-small");
    AppSettings::global()->setAiModelPath("whisper-small", model);
    AutoEditRequest r;
    r.files = {speechVideo()};
    r.format = 2;
    r.length = 3;
    r.speech = r.captions = true;
    r.showEditing = false;
    const bool ok = w.autoEdit(r);
    AppSettings::global()->setAiModelPath("whisper-small", before);
    ASSERT_TRUE(ok);
    EXPECT_EQ(w.lastAutoEditStyle().toStdString(), "talk");
    Project* p = w.project();
    EXPECT_EQ(p->settings().height, 1920);
    int pictures = 0, sounds = 0;
    QStringList captions;
    for (const Track& tr : p->timeline()->tracks())
        for (const Clip& c : tr.clips) {
            if (c.kind == ClipKind::Media)
                (tr.type == TrackType::Video ? pictures : sounds)++;
            if (c.kind == ClipKind::Text && c.content.contains(QLatin1String(kSubtitleKey))) {
                captions << TextStyle::fromJson(c.content).text;
                // Vertical: at about 70 % of the height, above the app's buttons.
                EXPECT_NEAR(c.props.value(prop::PosY).value, 1920 * 0.20, 1.0);
            }
        }
    EXPECT_GE(pictures, 1);
    EXPECT_EQ(pictures, sounds) << "every sentence keeps its voice";
    const QString all = captions.join(' ');
    EXPECT_TRUE(all.contains("welcome", Qt::CaseInsensitive)) << all.toStdString();
    EXPECT_TRUE(all.contains("watching", Qt::CaseInsensitive)) << all.toStdString();
    EXPECT_LT(p->timeline()->duration(), 12 * S) << "the silent tail is cut";
    QFile::remove(p->filePath());
}

// ---------------------------------------------------------------- "Change it" (one click, one undo step)
namespace {
QString makeMusic(const QString& dir, double seconds)
{
    const QString f = QDir(dir).filePath("music.m4a");
    QProcess p;
    p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
            {"-hide_banner", "-loglevel", "error", "-y", "-f", "lavfi", "-i",
             QStringLiteral("sine=frequency=220:duration=%1,volume=0.4").arg(seconds), "-c:a", "aac", f});
    p.waitForFinished(60000);
    return f;
}
const Track* musicTrack(const Project& p)
{
    for (const Track& t : p.timeline()->tracks())
        if (t.type == TrackType::Audio)
            for (const Clip& c : t.clips)
                if (const MediaItem* m = p.findMedia(c.mediaId); m && m->type == MediaType::Audio)
                    return &t;
    return nullptr;
}
} // namespace

TEST(MainWindow, ChangeItWithOneClick)
{
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    QTemporaryDir dir;
    AutoEditRequest r;
    r.files = test::makeBulkSet(dir.path(), 8);
    r.music = makeMusic(dir.path(), 60);
    r.format = 1;
    r.speech = r.captions = false;
    r.showEditing = false;
    EXPECT_FALSE(w.hasAutoEdit());
    ASSERT_TRUE(w.autoEdit(r));
    ASSERT_TRUE(w.hasAutoEdit());
    Project* p = w.project();
    UndoStack* u = p->undoStack();
    const QVector<Track> made = p->timeline()->tracks();
    const double length = time::toSeconds(p->timeline()->duration());

    // The whole Auto Edit is one undo step.
    u->undo();
    EXPECT_EQ(p->timeline()->duration(), 0);
    u->redo();
    EXPECT_EQ(p->timeline()->tracks(), made);

    // Music level: instant, one undo step.
    const int steps = u->index();
    std::cout << "[ info ] " << w.changeAutoEdit(AutoChange::MusicQuieter).toStdString() << std::endl;
    ASSERT_TRUE(musicTrack(*p));
    EXPECT_EQ(musicTrack(*p)->volumeDb, -4.0);
    EXPECT_EQ(u->index(), steps + 1);
    EXPECT_FALSE(w.changeAutoEdit(AutoChange::CaptionsBigger).isEmpty()) << "says why (no captions)";
    EXPECT_EQ(u->index(), steps + 1) << "nothing to change: no undo step";

    // Shorter: made again with shorter scenes; the music level is kept.
    const QString shorter = w.changeAutoEdit(AutoChange::Shorter);
    std::cout << "[ info ] " << shorter.toStdString() << std::endl;
    EXPECT_LT(time::toSeconds(p->timeline()->duration()), length - 1) << shorter.toStdString();
    EXPECT_EQ(u->index(), steps + 2);
    ASSERT_TRUE(musicTrack(*p));
    EXPECT_EQ(musicTrack(*p)->volumeDb, -4.0) << "the earlier change is kept";

    // Another style: one undo step back to the old one.
    const QString styleBefore = w.lastAutoEditStyle();
    const QVector<Track> beforeStyle = p->timeline()->tracks();
    std::cout << "[ info ] " << w.changeAutoEdit(AutoChange::OtherStyle).toStdString() << std::endl;
    EXPECT_NE(w.lastAutoEditStyle(), styleBefore);
    u->undo();
    EXPECT_EQ(p->timeline()->tracks(), beforeStyle);

    // Music off.
    w.changeAutoEdit(AutoChange::MusicOff);
    EXPECT_FALSE(musicTrack(*p));
    u->undo();
    EXPECT_TRUE(musicTrack(*p));
    QFile::remove(p->filePath());
}

TEST(MainWindow, ChangeItCaptionsOnATalk)
{
    const QString model = whisperModel();
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (model.isEmpty() || !w.ai().available())
        GTEST_SKIP() << "AI plugin or Whisper model not available";
    const QString before = AppSettings::global()->aiModelPath("whisper-small");
    AppSettings::global()->setAiModelPath("whisper-small", model);
    AutoEditRequest r;
    r.files = {speechVideo()};
    r.format = 2;
    r.showEditing = false;
    const bool ok = w.autoEdit(r);
    ASSERT_TRUE(ok);
    Project* p = w.project();
    auto firstCaption = [&]() -> std::pair<const Track*, const Clip*> {
        for (const Track& t : p->timeline()->tracks())
            for (const Clip& c : t.clips)
                if (c.kind == ClipKind::Text && c.content.contains(QLatin1String(kSubtitleKey)))
                    return {&t, &c};
        return {nullptr, nullptr};
    };
    ASSERT_TRUE(firstCaption().second);
    const double size = TextStyle::fromJson(firstCaption().second->content).size;
    const double y = firstCaption().second->props.value(prop::PosY).value;
    w.changeAutoEdit(AutoChange::CaptionsBigger);
    EXPECT_NEAR(TextStyle::fromJson(firstCaption().second->content).size, size * 1.15, 0.5);
    w.changeAutoEdit(AutoChange::CaptionsHigher);
    EXPECT_NEAR(firstCaption().second->props.value(prop::PosY).value, y - 0.04 * 1920, 0.5);
    w.changeAutoEdit(AutoChange::CaptionsOnOff);
    EXPECT_TRUE(firstCaption().first->hidden);
    w.changeAutoEdit(AutoChange::CaptionsOnOff);
    EXPECT_FALSE(firstCaption().first->hidden);
    // A rebuilt video keeps the caption changes.
    const QString result = w.changeAutoEdit(AutoChange::OtherStyle);
    std::cout << "[ info ] " << result.toStdString() << std::endl;
    AppSettings::global()->setAiModelPath("whisper-small", before);
    ASSERT_TRUE(firstCaption().second) << result.toStdString();
    const QSize canvas(p->settings().width, p->settings().height);
    const double normal = canvas.height() > canvas.width() ? canvas.width() * 0.06 : std::min(canvas.height(), canvas.width()) * 0.05;
    EXPECT_NEAR(TextStyle::fromJson(firstCaption().second->content).size, normal * 1.15, 1.0);
    QFile::remove(p->filePath());
}

// ---------------------------------------------------------------- "Tell me what to change" (typed)
TEST(EditWishes, UnderstandsEverydayWords)
{
    using K = EditWish::Kind;
    auto kinds = [](const QString& p) {
        QVector<K> k;
        for (const EditWish& w : understandWishes(p))
            k << w.kind;
        return k;
    };
    EXPECT_EQ(kinds("make it shorter"), QVector<K>{K::Shorter});
    EXPECT_EQ(kinds("it's too long"), QVector<K>{K::Shorter});
    EXPECT_EQ(kinds("make it longer please"), QVector<K>{K::Longer});
    EXPECT_EQ(kinds("bigger captions and make them yellow"), (QVector<K>{K::CaptionsBigger, K::CaptionColour}));
    EXPECT_EQ(kinds("move the subtitles up"), QVector<K>{K::CaptionsHigher});
    EXPECT_EQ(kinds("captions lower"), QVector<K>{K::CaptionsLower});
    EXPECT_EQ(kinds("no captions"), QVector<K>{K::CaptionsOff});
    EXPECT_EQ(kinds("add captions"), QVector<K>{K::CaptionsOn});
    EXPECT_EQ(kinds("the music is too loud"), QVector<K>{K::MusicQuieter});
    EXPECT_EQ(kinds("music louder"), QVector<K>{K::MusicLouder});
    EXPECT_EQ(kinds("remove the music"), QVector<K>{K::MusicOff});
    EXPECT_EQ(kinds("use a different song"), QVector<K>{K::MusicChange});
    EXPECT_EQ(kinds("try another style"), QVector<K>{K::OtherStyle});
    EXPECT_EQ(kinds("make it a product ad"), QVector<K>{K::Style});
    EXPECT_EQ(kinds("make it vertical for TikTok"), QVector<K>{K::Format});
    EXPECT_EQ(kinds("make it for youtube"), QVector<K>{K::Format});
    EXPECT_EQ(kinds("undo"), QVector<K>{K::Undo});
    EXPECT_EQ(kinds("put text behind them"), QVector<K>{K::TextBehind});
    EXPECT_EQ(kinds("change the background to a beach"), QVector<K>{K::Background});
    EXPECT_EQ(kinds("add some stickers"), QVector<K>{K::NotYet});
    EXPECT_EQ(kinds("make it purple elephants dance"), QVector<K>{K::Unknown});

    const QVector<EditWish> len = understandWishes("make it 30 seconds");
    ASSERT_EQ(len.size(), 1);
    EXPECT_EQ(len[0].kind, K::LengthSeconds);
    EXPECT_EQ(len[0].seconds, 30);
    EXPECT_EQ(understandWishes("about a minute long").value(0).seconds, 60);
    EXPECT_EQ(understandWishes("cut it to 45s").value(0).seconds, 45);
    EXPECT_EQ(understandWishes("half a minute").value(0).seconds, 30);
    EXPECT_EQ(understandWishes("make it 1.5 minutes").value(0).seconds, 90);

    const EditWish drop = understandWishes("remove sentence 3").value(0);
    EXPECT_EQ(drop.kind, K::DropPart);
    EXPECT_EQ(drop.sentence, 3);
    EXPECT_EQ(understandWishes("delete the last part").value(0).sentence, -1);
    EXPECT_EQ(understandWishes("cut the second sentence").value(0).sentence, 2);
    const EditWish about = understandWishes("cut the part about the weather").value(0);
    EXPECT_EQ(about.kind, K::DropPart);
    EXPECT_EQ(about.text.toStdString(), "weather");
    const EditWish says = understandWishes("remove where he says thank you").value(0);
    EXPECT_EQ(says.kind, K::DropPart);
    EXPECT_EQ(says.text.toStdString(), "thank you");
    const EditWish first = understandWishes("start with the part about the gym").value(0);
    EXPECT_EQ(first.kind, K::StartWith);
    EXPECT_EQ(first.text.toStdString(), "gym");
    const EditWish quoted = understandWishes("remove “I'm good”").value(0);
    EXPECT_EQ(quoted.kind, K::DropPart);
    EXPECT_EQ(quoted.text.toStdString(), "I'm good");

    const EditWish title = understandWishes("title \"MEAL PLAN, Part 2\"").value(0);
    EXPECT_EQ(title.kind, K::Title);
    EXPECT_EQ(title.text.toStdString(), "MEAL PLAN, Part 2") << "quotes keep commas and capitals";
    EXPECT_EQ(understandWishes("remove the title").value(0).kind, K::NoTitle);
    const EditWish colour = understandWishes("make the captions yellow").value(0);
    EXPECT_EQ(colour.kind, K::CaptionColour);
    EXPECT_EQ(colour.colour, 0xFFFFE135u);
}

TEST(TalkEdit, LeavesOutAndKeepsWhatIsAskedFor)
{
    const SpeechWords w = talkWords({"Hello and welcome to my review of this phone.", "The weather was terrible all week.",
                                     "The camera takes beautiful pictures at night.", "Thank you for watching."});
    const TalkPlan p = planTalk(w, w.last().end + S, 0, nullptr, {"weather"});
    QString said;
    for (const TalkSegment& s : p.segments)
        said += s.text + ' ';
    EXPECT_FALSE(said.contains("weather")) << said.toStdString();
    EXPECT_TRUE(said.contains("camera"));
    EXPECT_EQ(p.asked, 1);
    EXPECT_TRUE(talkTextMatches("The camera takes beautiful pictures at night.", "pictures at night"));
    EXPECT_TRUE(talkTextMatches("Thank you for watching.", "The camera takes beautiful pictures at night. Thank you for watching."));
    EXPECT_FALSE(talkTextMatches("Thank you for watching.", "the camera"));
}

TEST(MainWindow, TypedChangesOnATalk)
{
    const QString model = whisperModel();
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (model.isEmpty() || !w.ai().available())
        GTEST_SKIP() << "AI plugin or Whisper model not available";
    const QString before = AppSettings::global()->aiModelPath("whisper-small");
    AppSettings::global()->setAiModelPath("whisper-small", model);
    AutoEditRequest r;
    r.files = {speechVideo()};
    r.format = 2;
    r.showEditing = false;
    ASSERT_TRUE(w.autoEdit(r));
    Project* p = w.project();
    auto captions = [&] {
        QStringList out;
        for (const Track& t : p->timeline()->tracks())
            for (const Clip& c : t.clips)
                if (c.kind == ClipKind::Text && c.content.contains(QLatin1String(kSubtitleKey)))
                    out << TextStyle::fromJson(c.content).text;
        return out.join(' ');
    };
    auto captionFill = [&]() -> quint32 {
        for (const Track& t : p->timeline()->tracks())
            for (const Clip& c : t.clips)
                if (c.kind == ClipKind::Text && c.content.contains(QLatin1String(kSubtitleKey)))
                    return TextStyle::fromJson(c.content).fill;
        return 0;
    };
    ASSERT_TRUE(captions().contains("weather", Qt::CaseInsensitive)) << captions().toStdString();
    const int steps = p->undoStack()->index();
    const QString answer = w.applyWishes("remove the part about the weather and make the captions yellow");
    std::cout << "[ info ] " << answer.toStdString() << std::endl;
    EXPECT_FALSE(captions().contains("weather", Qt::CaseInsensitive)) << captions().toStdString();
    EXPECT_TRUE(captions().contains("sea", Qt::CaseInsensitive)) << "the rest stays";
    EXPECT_EQ(captionFill(), 0xFFFFE135u);
    EXPECT_EQ(p->undoStack()->index(), steps + 1) << "one typed request = one undo step";

    // Start with the end; the earlier wishes stay.
    const QString answer2 = w.applyWishes("start with the part about watching");
    std::cout << "[ info ] " << answer2.toStdString() << std::endl;
    EXPECT_TRUE(captions().startsWith("Thank you", Qt::CaseInsensitive)) << captions().toStdString();
    EXPECT_FALSE(captions().contains("weather", Qt::CaseInsensitive));
    EXPECT_EQ(captionFill(), 0xFFFFE135u);

    // Not understood: nothing changes, and it says so.
    const int now = p->undoStack()->index();
    const QString answer3 = w.applyWishes("purple elephants");
    EXPECT_TRUE(answer3.contains("didn't understand")) << answer3.toStdString();
    EXPECT_EQ(p->undoStack()->index(), now);
    EXPECT_TRUE(w.applyWishes("undo").contains("Undone"));
    AppSettings::global()->setAiModelPath("whisper-small", before);
    QFile::remove(p->filePath());
}

TEST(EditWishes, UnderstandsTheLook)
{
    using K = EditWish::Kind;
    const EditWish behind = understandWishes("put \"MEAL PLAN\" behind me").value(0);
    EXPECT_EQ(behind.kind, K::TextBehind);
    EXPECT_EQ(behind.text.toStdString(), "MEAL PLAN");
    EXPECT_EQ(understandWishes("add MEAL PLAN behind them").value(0).text.toStdString(), "MEAL PLAN") << "capitals count as the words";
    EXPECT_EQ(understandWishes("text behind me saying Day One").value(0).text.toStdString(), "Day One");
    const EditWish shortly = understandWishes("put \"GO\" behind him for 5 seconds").value(0);
    EXPECT_EQ(shortly.seconds, 5);
    EXPECT_EQ(understandWishes("remove the text behind them").value(0).kind, K::NoTextBehind);

    // The user's own words, earlier: "remove this bg and text add to behind them".
    const QVector<EditWish> own = understandWishes("remove this bg and text add to behind them");
    ASSERT_EQ(own.size(), 2);
    EXPECT_EQ(own[0].kind, K::Background);
    EXPECT_EQ(own[0].background, 2);
    EXPECT_EQ(own[1].kind, K::TextBehind);
    EXPECT_TRUE(own[1].text.isEmpty()) << "asks for the words";

    EXPECT_EQ(understandWishes("blur the background").value(0).background, 1);
    const EditWish green = understandWishes("make the background green").value(0);
    EXPECT_EQ(green.background, 2);
    EXPECT_EQ(green.colour, 0xFF34C759u);
    EXPECT_EQ(understandWishes("background #102030").value(0).colour, 0xFF102030u);
    EXPECT_EQ(understandWishes("use my own picture as the background").value(0).background, 3);
    EXPECT_EQ(understandWishes("put the original background back").value(0).background, 0);
    EXPECT_EQ(understandWishes("background music quieter").value(0).kind, K::MusicQuieter) << "not the picture";
    EXPECT_NE(understandWishes("remove the background noise").value(0).kind, K::Background);

    const EditWish logo = understandWishes("add my logo bottom left").value(0);
    EXPECT_EQ(logo.kind, K::Logo);
    EXPECT_EQ(logo.corner, 2);
    EXPECT_EQ(understandWishes("logo").value(0).corner, 1) << "top right unless asked";
    EXPECT_EQ(understandWishes("remove the watermark").value(0).kind, K::NoLogo);

    auto effect = [](const QString& p) { const EditWish w = understandWishes(p).value(0); return w.kind == K::Effect ? w.text : QString(); };
    EXPECT_EQ(effect("make it black and white").toStdString(), "bw") << "\"and\" inside a name does not split";
    EXPECT_EQ(effect("B&W please").toStdString(), "bw");
    EXPECT_EQ(effect("give it a vintage look").toStdString(), "vintage");
    EXPECT_EQ(effect("warmer colours").toStdString(), "warm");
    EXPECT_EQ(effect("add a glow").toStdString(), "glow");
    EXPECT_EQ(effect("film grain").toStdString(), "grain");
    EXPECT_TRUE(understandWishes("remove the glow").value(0).off);
    EXPECT_EQ(understandWishes("no effects").value(0).kind, K::NoEffects);
    EXPECT_EQ(understandWishes("add some effects").value(0).kind, K::Unknown) << "asks which";

    EXPECT_EQ(understandWishes("add confetti").value(0).text.toStdString(), "confetti");
    EXPECT_EQ(understandWishes("make it snow").value(0).text.toStdString(), "snow");
    const EditWish noSnow = understandWishes("no snow").value(0);
    EXPECT_EQ(noSnow.kind, K::Particles);
    EXPECT_TRUE(noSnow.text.isEmpty());

    EXPECT_EQ(understandWishes("slow zoom").value(0).text.toStdString(), "zoom");
    EXPECT_EQ(understandWishes("add camera shake").value(0).text.toStdString(), "shake");
    EXPECT_EQ(understandWishes("no movement").value(0).kind, K::Motion);
    EXPECT_TRUE(understandWishes("keep it still").value(0).text.isEmpty());
    EXPECT_EQ(understandWishes("slow motion").value(0).kind, K::NotYet);

    // Mixed with the earlier kinds.
    QVector<K> k;
    for (const EditWish& w : understandWishes("blur the background, put \"HELLO\" behind them and make the captions yellow"))
        k << w.kind;
    EXPECT_EQ(k, (QVector<K>{K::Background, K::TextBehind, K::CaptionColour}));
}

namespace {
int trackIndex(const Project& p, const QString& name)
{
    const QVector<Track>& t = p.timeline()->tracks();
    for (int i = 0; i < t.size(); ++i)
        if (t[i].name == name && !t[i].clips.isEmpty())
            return i;
    return -1;
}
} // namespace

// Instructions given with Auto Edit: the first video already follows them
// (no fixing afterwards), and the answer says what was understood.
TEST(MainWindow, FollowsTheInstructions)
{
    const QString samples = QStringLiteral("D:/devtools/opencv-4.14.0/opencv/sources/samples/data/");
    if (!QFileInfo::exists(samples + "basketball1.png"))
        GTEST_SKIP() << "sample pictures not available";
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    const QString beforeBrain = AppSettings::global()->aiModelPath("qwen3.5-4b");
    AppSettings::global()->setAiModelPath("qwen3.5-4b", QString()); // the rules only (instant)
    AutoEditRequest r;
    r.files = {samples + "basketball1.png", samples + "lena.jpg", samples + "basketball2.png", samples + "fruits.jpg"};
    r.showEditing = false;
    r.instructions = "vertical for TikTok, make it 12 seconds, black and white, title \"SUMMER\", add confetti";
    ASSERT_TRUE(w.autoEdit(r));
    Project* p = w.project();
    const QString answer = w.lastInstructionsAnswer();
    std::cout << "[ info ] " << answer.toStdString() << std::endl;
    EXPECT_FALSE(answer.contains(QStringLiteral("✗"))) << answer.toStdString();
    EXPECT_GE(answer.count(QStringLiteral("✓")), 5);
    EXPECT_GT(p->settings().height, p->settings().width) << "vertical";
    const double seconds = time::toSeconds(p->timeline()->duration());
    EXPECT_NEAR(seconds, 12, 3.5);
    ASSERT_GE(trackIndex(*p, "Effects"), 0) << "black and white";
    EXPECT_GE(trackIndex(*p, "Particles"), 0) << "confetti";
    bool title = false;
    for (const Track& t : p->timeline()->tracks())
        for (const Clip& c : t.clips)
            title = title || (c.kind == ClipKind::Text && TextStyle::fromJson(c.content).text.contains("SUMMER"));
    EXPECT_TRUE(title);
    EXPECT_EQ(p->undoStack()->undoText().toStdString(), "Auto Edit") << "the edit and the instructions are one undo step";
    // "Change it" keeps them (a later change does not lose the black and white).
    w.applyWishes("bigger captions");
    EXPECT_GE(trackIndex(*p, "Effects"), 0);

    // What it cannot do yet, or does not know, is said plainly; the rest still happens.
    AutoEditRequest r2 = r;
    r2.instructions = "landscape, remove sentence 2, add a sticker of a cat";
    ASSERT_TRUE(w.autoEdit(r2));
    const QString answer2 = w.lastInstructionsAnswer();
    std::cout << "[ info ] " << answer2.toStdString() << std::endl;
    EXPECT_TRUE(answer2.startsWith(QStringLiteral("✓"))) << answer2.toStdString();
    EXPECT_GE(answer2.count(QStringLiteral("✗")), 2) << answer2.toStdString();
    EXPECT_GT(w.project()->settings().width, w.project()->settings().height);

    // No instructions: nothing to answer.
    AutoEditRequest r3 = r;
    r3.instructions.clear();
    ASSERT_TRUE(w.autoEdit(r3));
    EXPECT_TRUE(w.lastInstructionsAnswer().isEmpty());
    AppSettings::global()->setAiModelPath("qwen3.5-4b", beforeBrain);
}

TEST(MainWindow, TheLookByAsking)
{
    const QString seg = QStringLiteral("D:/devtools/models/pphumanseg/human_segmentation_pphumanseg_2023mar.onnx");
    const QString samples = QStringLiteral("D:/devtools/opencv-4.14.0/opencv/sources/samples/data/");
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().available() || !QFileInfo::exists(seg) || !QFileInfo::exists(samples + "basketball1.png"))
        GTEST_SKIP() << "AI plugin, people model or sample pictures not available";
    const QString before = AppSettings::global()->aiModelPath("pphumanseg");
    AppSettings::global()->setAiModelPath("pphumanseg", seg);
    // With the depth model the blur is like a camera's: far things blur more.
    const QString depth = QStringLiteral("D:/devtools/models/depth-anything-v2-small/model.onnx");
    const bool withDepth = QFileInfo::exists(depth) && w.ai().supportsTensors();
    const QString beforeDepth = AppSettings::global()->aiModelPath("depth-anything-v2-small");
    AppSettings::global()->setAiModelPath("depth-anything-v2-small", withDepth ? depth : QString());
    QTemporaryDir dir;
    QImage logoImg(200, 100, QImage::Format_ARGB32);
    logoImg.fill(0xFFFF0000);
    const QString logo = QDir(dir.path()).filePath("logo.png");
    ASSERT_TRUE(logoImg.save(logo));

    AutoEditRequest r;
    r.files = {samples + "basketball1.png", samples + "lena.jpg", samples + "basketball2.png"};
    r.format = 1;
    r.showEditing = false;
    ASSERT_TRUE(w.autoEdit(r));
    Project* p = w.project();
    QStringList asked;
    auto ask = [&](const QString& kind) {
        asked << kind;
        return kind == "logo" ? logo : QString();
    };

    int steps = p->undoStack()->index();
    QElapsedTimer t;
    t.start();
    const QString answer = w.applyWishes("blur the background and put \"HELLO\" behind them", ask);
    std::cout << "[ info ] " << answer.toStdString() << " (" << t.elapsed() << " ms)" << std::endl;
    EXPECT_EQ(p->undoStack()->index(), steps + 1) << "one request = one undo step";
    const int bg = trackIndex(*p, "Background"), behind = trackIndex(*p, "Text behind"), people = trackIndex(*p, "People"),
              mask = trackIndex(*p, "People mask");
    ASSERT_GE(bg, 0) << answer.toStdString();
    EXPECT_LT(bg, behind);
    EXPECT_LT(behind, people);
    EXPECT_EQ(mask, people + 1) << "the mask is the layer right above the people";
    const QVector<Track> tracks = p->timeline()->tracks();
    ASSERT_EQ(tracks[people].clips.size(), tracks[mask].clips.size());
    for (int i = 0; i < tracks[people].clips.size(); ++i) {
        const Clip& person = tracks[people].clips[i];
        const Clip& m = tracks[mask].clips[i];
        EXPECT_EQ(LayerLook::fromJson(person.look).matte, MatteMode::Luma);
        EXPECT_EQ(person.start, m.start);
        EXPECT_EQ(person.duration, m.duration);
        ASSERT_NE(p->findMedia(m.mediaId), nullptr);
        EXPECT_TRUE(QFileInfo::exists(p->findMedia(m.mediaId)->path));
    }
    EXPECT_EQ(TextStyle::fromJson(tracks[behind].clips.first().content).text.toStdString(), "HELLO");
    auto hasEffect = [](const Clip& c, const char* type) {
        for (const EffectRef& e : LayerLook::fromJson(c.look).effects)
            if (e.type == QLatin1String(type))
                return true;
        return false;
    };
    for (const Clip& c : tracks[bg].clips)
        EXPECT_TRUE(hasEffect(c, "lensblur")) << "a camera lens blur";
    const int nearBg = trackIndex(*p, "Background (near)"), focus = trackIndex(*p, "Focus map");
    if (withDepth) {
        ASSERT_GE(nearBg, 0) << answer.toStdString();
        EXPECT_EQ(nearBg, bg + 1);
        EXPECT_EQ(focus, nearBg + 1) << "the focus map is the matte right above the near blur";
        EXPECT_LT(focus, behind);
        ASSERT_EQ(tracks[nearBg].clips.size(), tracks[focus].clips.size());
        for (int i = 0; i < tracks[nearBg].clips.size(); ++i) {
            const Clip& n = tracks[nearBg].clips[i];
            EXPECT_EQ(LayerLook::fromJson(n.look).matte, MatteMode::Luma);
            EXPECT_TRUE(hasEffect(n, "lensblur"));
            EXPECT_EQ(n.start, tracks[focus].clips[i].start);
            EXPECT_EQ(n.duration, tracks[focus].clips[i].duration);
            ASSERT_NE(p->findMedia(tracks[focus].clips[i].mediaId), nullptr);
        }
    } else {
        EXPECT_LT(nearBg, 0) << "without the depth model: one even lens blur";
    }

    // The people are drawn over the words: the frame with the people layer differs from the one without.
    const Clip first = tracks[people].clips.first();
    const Flicks at = first.start + first.duration / 2;
    const QSize canvas(p->settings().width / 2, p->settings().height / 2);
    Compositor comp;
    const QImage withPeople = comp.render(*buildRenderContext(*p, {}, false), at, canvas);
    {
        QVector<Track> noPeople = tracks;
        noPeople[people].hidden = noPeople[mask].hidden = true;
        Project copy;
        copy.setSettings(p->settings());
        for (const MediaItem& m : p->media())
            copy.insertMedia(copy.mediaCount(), m);
        copy.timeline()->setTracks(noPeople);
        const QImage without = comp.render(*buildRenderContext(copy, {}, false), at, canvas);
        long diff = 0;
        for (int y = 0; y < canvas.height(); y += 2)
            for (int x = 0; x < canvas.width(); x += 2)
                diff += std::abs(qGray(withPeople.pixel(x, y)) - qGray(without.pixel(x, y))) > 30;
        std::cout << "[ info ] pixels changed by the people layer: " << diff * 4 << std::endl;
        EXPECT_GT(diff, 200);
        withPeople.save(QDir(dir.path()).filePath("look.png"));
        if (qEnvironmentVariableIsSet("MF_KEEP_LOOK"))
            withPeople.save(qEnvironmentVariable("MF_KEEP_LOOK"));
    }

    // More at once, then take parts away.
    steps = p->undoStack()->index();
    const QString answer2 = w.applyWishes("black and white, add confetti and my logo top left", ask);
    std::cout << "[ info ] " << answer2.toStdString() << std::endl;
    EXPECT_EQ(p->undoStack()->index(), steps + 1);
    EXPECT_TRUE(asked.contains("logo"));
    ASSERT_GE(trackIndex(*p, "Effects"), 0);
    ASSERT_GE(trackIndex(*p, "Particles"), 0);
    const int logoTrack = trackIndex(*p, "Logo");
    ASSERT_GE(logoTrack, 0);
    for (int i = logoTrack + 1; i < p->timeline()->tracks().size(); ++i)
        EXPECT_NE(p->timeline()->tracks()[i].type, TrackType::Video) << "the logo is above every picture";
    const Clip& logoClip = p->timeline()->tracks()[logoTrack].clips.first();
    EXPECT_LT(logoClip.props.value(prop::PosX).value, 0);
    EXPECT_LT(logoClip.props.value(prop::PosY).value, 0);
    EXPECT_GE(trackIndex(*p, "People"), 0) << "the earlier look stays";
    EXPECT_GT(trackIndex(*p, "Effects"), trackIndex(*p, "People mask"));

    w.applyWishes("no effects, original background", ask);
    EXPECT_LT(trackIndex(*p, "Effects"), 0);
    EXPECT_LT(trackIndex(*p, "Background"), 0);
    EXPECT_LT(trackIndex(*p, "Background (near)"), 0);
    EXPECT_LT(trackIndex(*p, "Focus map"), 0);
    EXPECT_GE(trackIndex(*p, "Text behind"), 0);
    EXPECT_GE(trackIndex(*p, "People"), 0) << "the words are still behind the people";
    w.applyWishes("remove the text behind them", ask);
    EXPECT_LT(trackIndex(*p, "People"), 0) << "nothing left for the people layer to do";
    EXPECT_GE(trackIndex(*p, "Particles"), 0);
    EXPECT_TRUE(w.applyWishes("undo").contains("Undone"));
    EXPECT_GE(trackIndex(*p, "Text behind"), 0);

    // Without the people model it says what is needed, and the rest still happens.
    AppSettings::global()->setAiModelPath("pphumanseg", QString());
    const QString answer3 = w.applyWishes("blur the background and add snow", ask);
    std::cout << "[ info ] " << answer3.toStdString() << std::endl;
    EXPECT_TRUE(answer3.contains("people model")) << answer3.toStdString();
    AppSettings::global()->setAiModelPath("pphumanseg", before);
    AppSettings::global()->setAiModelPath("depth-anything-v2-small", beforeDepth);
    QFile::remove(p->filePath());
}

// A real talking video (set MF_REAL_VOICE): the look on it, with frames saved to MF_KEEP_LOOK_DIR.
TEST(MainWindow, TheLookOnARealVideo)
{
    const QString file = qEnvironmentVariable("MF_REAL_VOICE");
    const QString seg = QStringLiteral("D:/devtools/models/pphumanseg/human_segmentation_pphumanseg_2023mar.onnx");
    const QString model = whisperModel();
    if (file.isEmpty() || !QFileInfo::exists(file) || model.isEmpty() || !QFileInfo::exists(seg))
        GTEST_SKIP() << "set MF_REAL_VOICE to a talking video";
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().available())
        GTEST_SKIP() << "AI plugin not available";
    const QString beforeSeg = AppSettings::global()->aiModelPath("pphumanseg");
    const QString beforeWhisper = AppSettings::global()->aiModelPath("whisper-small");
    AppSettings::global()->setAiModelPath("pphumanseg", seg);
    AppSettings::global()->setAiModelPath("whisper-small", model);
    const QString depth = QStringLiteral("D:/devtools/models/depth-anything-v2-small/model.onnx");
    const QString beforeDepth = AppSettings::global()->aiModelPath("depth-anything-v2-small");
    AppSettings::global()->setAiModelPath("depth-anything-v2-small", QFileInfo::exists(depth) ? depth : QString());
    AutoEditRequest r;
    r.files = {file};
    r.format = 2;
    r.length = 1;
    r.showEditing = false;
    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(w.autoEdit(r));
    std::cout << "[ perf ] Auto Edit: " << t.elapsed() / 1000 << " s" << std::endl;
    Project* p = w.project();
    t.restart();
    const QString answer = w.applyWishes("blur the background and put \"MEAL PLAN\" behind me");
    std::cout << "[ info ] " << answer.toStdString() << std::endl;
    std::cout << "[ perf ] the look (first time, with the people mask): " << t.elapsed() / 1000 << " s" << std::endl;
    ASSERT_GE(trackIndex(*p, "People"), 0);
    t.restart();
    const QString answer2 = w.applyWishes("black and white and add dust");
    std::cout << "[ info ] " << answer2.toStdString() << " (" << t.elapsed() << " ms)" << std::endl;
    const QString out = qEnvironmentVariable("MF_KEEP_LOOK_DIR");
    if (!out.isEmpty()) {
        QDir().mkpath(out);
        const RenderContextPtr ctx = buildRenderContext(*p, {}, false);
        Compositor comp;
        const QSize canvas(p->settings().width / 2, p->settings().height / 2);
        for (double s : {1.5, 4.0, 10.0})
            comp.render(*ctx, time::fromSeconds(s), canvas).save(QDir(out).filePath(QStringLiteral("look-%1s.png").arg(s)));
        w.applyWishes("undo");
        const RenderContextPtr ctx2 = buildRenderContext(*p, {}, false);
        comp.render(*ctx2, time::fromSeconds(1.5), canvas).save(QDir(out).filePath(QStringLiteral("look-colour-1.5s.png")));
    }
    AppSettings::global()->setAiModelPath("pphumanseg", beforeSeg);
    AppSettings::global()->setAiModelPath("whisper-small", beforeWhisper);
    AppSettings::global()->setAiModelPath("depth-anything-v2-small", beforeDepth);
    QFile::remove(p->filePath());
}

// A real video in any language (set MF_REAL_VOICE): the language is found
// first and the speech model chosen for it; the captions are printed.
TEST(MainWindow, ListensInTheRightLanguage)
{
    const QString file = qEnvironmentVariable("MF_REAL_VOICE");
    const QString small = whisperModel();
    const QString big = QStringLiteral("D:/devtools/models/whisper-large-turbo/model.bin");
    if (file.isEmpty() || !QFileInfo::exists(file) || small.isEmpty() || !QFileInfo::exists(big))
        GTEST_SKIP() << "set MF_REAL_VOICE to a video with speech";
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().available())
        GTEST_SKIP() << "AI plugin not available";
    const QString beforeSmall = AppSettings::global()->aiModelPath("whisper-small");
    const QString beforeBig = AppSettings::global()->aiModelPath("whisper-large-turbo");
    AppSettings::global()->setAiModelPath("whisper-small", small);
    AppSettings::global()->setAiModelPath("whisper-large-turbo", big);
    // The editing brain too, when it is on this PC (MF_NO_BRAIN=1 to compare without it).
    const QString brain = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    const QString beforeBrain = AppSettings::global()->aiModelPath("qwen3.5-4b");
    AppSettings::global()->setAiModelPath("qwen3.5-4b", QFileInfo::exists(brain) && qEnvironmentVariableIsEmpty("MF_NO_BRAIN") ? brain : QString());
    static QStringList logged;
    logged.clear();
    static QtMessageHandler previous = nullptr;
    previous = qInstallMessageHandler([](QtMsgType t, const QMessageLogContext& c, const QString& m) {
        if (m.startsWith("Auto Edit"))
            logged << m;
        if (previous)
            previous(t, c, m);
    });
    AutoEditRequest r;
    r.files = {file};
    r.showEditing = false;
    QElapsedTimer t;
    t.start();
    ASSERT_TRUE(w.autoEdit(r));
    qInstallMessageHandler(previous);
    std::cout << "[ perf ] Auto Edit: " << t.elapsed() / 1000 << " s" << std::endl;
    for (const QString& l : logged)
        std::cout << "[ log  ] " << l.toStdString() << std::endl;
    for (const Track& tr : w.project()->timeline()->tracks())
        for (const Clip& c : tr.clips)
            if (c.kind == ClipKind::Text && c.content.contains(QLatin1String(kSubtitleKey)))
                std::cout << "[ cap  ] " << time::toSeconds(c.start) << " s: " << TextStyle::fromJson(c.content).text.toStdString() << std::endl;
    EXPECT_TRUE(std::any_of(logged.begin(), logged.end(), [](const QString& l) { return l.contains("language"); }));
    AppSettings::global()->setAiModelPath("whisper-small", beforeSmall);
    AppSettings::global()->setAiModelPath("whisper-large-turbo", beforeBig);
    AppSettings::global()->setAiModelPath("qwen3.5-4b", beforeBrain);
    QFile::remove(w.project()->filePath());
}

TEST(Brain, AsksForOneRatingPerSentence)
{
    const BrainAsk a = rateSentencesAsk({"Hello everyone.", "Protein first, always.", "Uh get to get to the."});
    EXPECT_TRUE(a.user.contains("1. Hello everyone."));
    EXPECT_TRUE(a.user.contains("3. Uh get to get to the."));
    EXPECT_EQ(a.grammar.count(" r"), 3) << a.grammar.toStdString();
    EXPECT_EQ(parseRatings(R"({"ratings":[5,9,0]})", 3), (QVector<int>{5, 9, 0}));
    EXPECT_TRUE(parseRatings(R"({"ratings":[5,9]})", 3).isEmpty()) << "one per sentence, or nothing";
    EXPECT_TRUE(parseRatings("not json", 3).isEmpty());
}

TEST(TalkEdit, TheAiLeavesOutWhatSaysNothing)
{
    const SpeechWords words = talkWords({"Welcome to the show today.", "We train hard every single morning.",
                                         "And we got to get to get to the end.", "Thanks for watching everyone."});
    const QVector<TalkSentence> s = talkSentences(words);
    ASSERT_EQ(s.size(), 4);
    const TalkPlan without = planTalk(words, 0, 0);
    EXPECT_EQ(without.kept, 4);
    const TalkPlan with = planTalk(words, 0, 0, nullptr, {}, {}, {5, 8, 0, 5});
    EXPECT_EQ(with.kept, 3);
    EXPECT_EQ(with.unclear, 1);
    for (const TalkSegment& seg : with.segments)
        EXPECT_FALSE(seg.text.contains("get to get to"));
    // A short version keeps what the AI rates highest.
    const TalkPlan shortOne = planTalk(words, 0, s[1].end - s[1].start + kFlicksPerSecond / 2, nullptr, {}, {}, {2, 9, 0, 2});
    ASSERT_EQ(shortOne.kept, 1);
    EXPECT_TRUE(shortOne.segments.first().text.contains("train hard"));
}

TEST(Brain, TheModelRatesByMeaning)
{
    const QString model = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    AiService ai;
    if (!QFileInfo::exists(model) || !ai.supportsChat())
        GTEST_SKIP() << "the brain model or the language model engine is not available";
    const QStringList sentences{"Hi everyone, welcome back to the channel.",
                                "The one thing that changed my results was eating protein with every meal.",
                                "And we got to get to get to the end and we got to get to.",
                                "Macgolts lacy on the 24 7.",
                                "Thank you so much for watching."};
    const BrainAsk a = rateSentencesAsk(sentences);
    QElapsedTimer t;
    t.start();
    QString error;
    const QString answer = ai.chat(model, a.system, a.user, a.grammar, a.maxTokens, &error);
    std::cout << "[ perf ] brain: " << t.elapsed() << " ms: " << answer.toStdString() << " " << error.toStdString() << std::endl;
    const QVector<int> r = parseRatings(answer, int(sentences.size()));
    ASSERT_EQ(r.size(), sentences.size()) << answer.toStdString();
    EXPECT_GE(r[1], 6) << "the key point";
    EXPECT_LE(r[2], 2) << "garbled";
    EXPECT_GT(r[1], r[2]);
    EXPECT_GT(r[1], r[3]);
}

// Every command the brain may answer with means exactly one thing to the rules.
TEST(Brain, EveryCommandIsUnderstoodByTheRules)
{
    using K = EditWish::Kind;
    const QVector<std::pair<const char*, K>> commands{
        {"undo", K::Undo}, {"shorter", K::Shorter}, {"much shorter", K::Shorter}, {"longer", K::Longer},
        {"much longer", K::Longer}, {"make it 45 seconds", K::LengthSeconds}, {"full length", K::FullLength},
        {"bigger captions", K::CaptionsBigger}, {"much bigger captions", K::CaptionsBigger},
        {"smaller captions", K::CaptionsSmaller}, {"captions higher", K::CaptionsHigher}, {"captions lower", K::CaptionsLower},
        {"captions on", K::CaptionsOn}, {"captions off", K::CaptionsOff}, {"captions light blue", K::CaptionColour},
        {"captions yellow", K::CaptionColour}, {"music quieter", K::MusicQuieter}, {"music louder", K::MusicLouder},
        {"no music", K::MusicOff}, {"change the music", K::MusicChange}, {"another style", K::OtherStyle},
        {"product style", K::Style}, {"event slideshow style", K::Style}, {"social ad style", K::Style},
        {"talking video style", K::Style}, {"make it vertical", K::Format}, {"make it landscape", K::Format},
        {"remove sentence 3", K::DropPart}, {"start with sentence 12", K::StartWith},
        {"remove the part about \"the price\"", K::DropPart}, {"start with the part about \"the gym\"", K::StartWith},
        {"title \"MEAL PLAN\"", K::Title}, {"no title", K::NoTitle}, {"put \"SALE and more\" behind me", K::TextBehind},
        {"no text behind", K::NoTextBehind}, {"blur the background", K::Background}, {"a red background", K::Background},
        {"a light blue background", K::Background}, {"the original background", K::Background},
        {"a new background picture", K::Background}, {"a plain background", K::Background}, {"logo top left", K::Logo},
        {"logo bottom right", K::Logo}, {"no logo", K::NoLogo}, {"no effects", K::NoEffects}, {"slow zoom", K::Motion},
        {"camera shake", K::Motion}, {"no movement", K::Motion}};
    for (const auto& [c, kind] : commands) {
        const QVector<EditWish> w = understandWishes(QString::fromUtf8(c));
        ASSERT_EQ(w.size(), 1) << c;
        EXPECT_EQ(int(w[0].kind), int(kind)) << c << ": " << w[0].understood.toStdString();
    }
    for (const char* e : {"black and white", "vintage", "warm colours", "cool colours", "brighter", "glow", "vignette", "film grain"}) {
        for (const bool off : {false, true}) {
            const QString c = (off ? QStringLiteral("remove ") : QString()) + QString::fromUtf8(e);
            const QVector<EditWish> w = understandWishes(c);
            ASSERT_EQ(w.size(), 1) << c.toStdString();
            EXPECT_EQ(w[0].kind, K::Effect) << c.toStdString();
            EXPECT_EQ(w[0].off, off) << c.toStdString();
        }
    }
    for (const char* p : {"confetti", "snow", "sparkles", "embers", "dust", "rain", "bubbles", "stars"}) {
        const QVector<EditWish> add = understandWishes(QStringLiteral("add ") + QString::fromUtf8(p));
        const QVector<EditWish> no = understandWishes(QStringLiteral("no ") + QString::fromUtf8(p));
        ASSERT_EQ(add.size(), 1) << p;
        ASSERT_EQ(no.size(), 1) << p;
        EXPECT_EQ(add[0].kind, K::Particles) << p;
        EXPECT_FALSE(add[0].text.isEmpty()) << p;
        EXPECT_EQ(no[0].kind, K::Particles) << p;
        EXPECT_TRUE(no[0].text.isEmpty()) << p;
    }
    // Amounts, numbers and quoted text come through.
    EXPECT_EQ(understandWishes("much shorter")[0].amount, 2);
    EXPECT_EQ(understandWishes("make it 45 seconds")[0].seconds, 45);
    EXPECT_EQ(understandWishes("remove sentence 3")[0].sentence, 3);
    EXPECT_EQ(understandWishes("put \"SALE and more\" behind me")[0].text, "SALE and more");
    EXPECT_EQ(understandWishes("logo bottom right")[0].corner, 3);
    // The answer is read command by command; "cannot do" is kept as such.
    QStringList cmds;
    const QVector<EditWish> w = wishesFromAnswer(R"({"do":["much shorter","captions yellow","cannot do: a dancing cat"]})", &cmds);
    ASSERT_EQ(w.size(), 3);
    EXPECT_EQ(w[0].kind, K::Shorter);
    EXPECT_EQ(w[1].kind, K::CaptionColour);
    EXPECT_EQ(w[2].kind, K::NotYet);
    EXPECT_EQ(cmds.size(), 3);
    EXPECT_TRUE(wishesFromAnswer("nonsense").isEmpty());
    const BrainAsk a = wishesAsk("hazlo más corto", {"Hello.", "Protein first."});
    EXPECT_TRUE(a.user.contains("2. Protein first."));
    EXPECT_TRUE(a.user.contains("hazlo más corto"));
}

// The real model: other words and other languages become the right commands.
TEST(Brain, TheModelReadsWishes)
{
    const QString model = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    AiService ai;
    if (!QFileInfo::exists(model) || !ai.supportsChat())
        GTEST_SKIP() << "the brain model or the language model engine is not available";
    const QStringList talk{"Hi everyone, we have a coach here with us.",
                           "What do you think about this meal planning app?",
                           "It costs only five dollars a month, which is cheap.",
                           "The meal plan gives you macros, calories and protein.",
                           "Thank you so much for being here."};
    using K = EditWish::Kind;
    struct Case {
        const char* prompt;
        QVector<K> kinds;
    };
    const QVector<Case> cases{
        {"hazlo mucho más corto y pon los subtítulos amarillos", {K::Shorter, K::CaptionColour}},
        {"get rid of the bit where she talks about money", {K::DropPart}},
        {"make it feel like an old movie from the 50s", {K::Effect}},
        {"I want the words to pop more, they're tiny", {K::CaptionsBigger}},
    };
    // Ready ahead (as after Auto Edit): then every wish starts at once.
    QElapsedTimer ready;
    ready.start();
    ai.prepareChat(model, wishesAsk({}, {}).system).waitForFinished();
    std::cout << "[ perf ] brain ready for wishes in " << ready.elapsed() << " ms" << std::endl;
    for (const Case& c : cases) {
        const BrainAsk a = wishesAsk(QString::fromUtf8(c.prompt), talk);
        QElapsedTimer t;
        t.start();
        QString error;
        const QString answer = ai.chat(model, a.system, a.user, a.grammar, a.maxTokens, &error);
        std::cout << "[ perf ] wish in " << t.elapsed() << " ms: " << c.prompt << " -> " << answer.toStdString() << " "
                  << error.toStdString() << std::endl;
        const QVector<EditWish> w = wishesFromAnswer(answer);
        QVector<K> kinds;
        for (const EditWish& e : w)
            kinds << e.kind;
        EXPECT_EQ(kinds, c.kinds) << c.prompt << " -> " << answer.toStdString();
        if (c.kinds.first() == K::DropPart && !w.isEmpty())
            EXPECT_EQ(w[0].sentence, 3) << "the sentence about the price";
    }
}

// In the app: a wish the rules can't read (here in Spanish) goes to the
// brain, which names the part by its sentence; the rules then do it.
TEST(MainWindow, TheBrainReadsTypedWishes)
{
    const QString model = whisperModel();
    const QString brain = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (model.isEmpty() || !QFileInfo::exists(brain) || !w.ai().supportsChat())
        GTEST_SKIP() << "AI plugin, Whisper or the brain model not available";
    const QString beforeSmall = AppSettings::global()->aiModelPath("whisper-small");
    const QString beforeBrain = AppSettings::global()->aiModelPath("qwen3.5-4b");
    AppSettings::global()->setAiModelPath("whisper-small", model);
    AppSettings::global()->setAiModelPath("qwen3.5-4b", brain);
    AutoEditRequest r;
    r.files = {speechVideo()};
    r.format = 2;
    r.showEditing = false;
    ASSERT_TRUE(w.autoEdit(r));
    Project* p = w.project();
    auto captions = [&] {
        QStringList out;
        for (const Track& t : p->timeline()->tracks())
            for (const Clip& c : t.clips)
                if (c.kind == ClipKind::Text && c.content.contains(QLatin1String(kSubtitleKey)))
                    out << TextStyle::fromJson(c.content).text;
        return out.join(' ');
    };
    ASSERT_TRUE(captions().contains("weather", Qt::CaseInsensitive)) << captions().toStdString();
    const int steps = p->undoStack()->index();
    QElapsedTimer t;
    t.start();
    const QString answer = w.applyWishes(QString::fromUtf8("quita la parte donde habla del tiempo"));
    std::cout << "[ perf ] wish (brain): " << t.elapsed() << " ms\n[ info ] " << answer.toStdString() << std::endl;
    EXPECT_TRUE(answer.contains("editing brain")) << answer.toStdString();
    EXPECT_FALSE(captions().contains("weather", Qt::CaseInsensitive)) << captions().toStdString();
    EXPECT_TRUE(captions().contains("sea", Qt::CaseInsensitive)) << "the rest stays";
    EXPECT_EQ(p->undoStack()->index(), steps + 1) << "one typed request = one undo step";
    // English the rules know: no brain needed (instant).
    t.restart();
    const QString answer2 = w.applyWishes("music quieter");
    EXPECT_FALSE(answer2.contains("editing brain")) << answer2.toStdString();
    EXPECT_LT(t.elapsed(), 5000);
    AppSettings::global()->setAiModelPath("whisper-small", beforeSmall);
    AppSettings::global()->setAiModelPath("qwen3.5-4b", beforeBrain);
    QFile::remove(p->filePath());
}

TEST(Brain, AsksForTheStyleAndTheLook)
{
    QVector<ClipWords> clips(2);
    clips[0].seconds = 12;
    clips[0].shows = QStringList{"a birthday cake", "people at a party"};
    clips[0].people = 3;
    clips[0].quality = 0.8;
    clips[1].video = false;
    clips[1].shows = QStringList{"a family"};
    clips[1].quality = 0.2;
    const QString d = describeClips(clips, "Happy birthday Anna!", true, "");
    EXPECT_TRUE(d.contains("Clip 1 (video 12 s): a birthday cake, people at a party; 3 face(s)")) << d.toStdString();
    EXPECT_TRUE(d.contains("Clip 2 (photo): a family; dim or blurry")) << d.toStdString();
    EXPECT_TRUE(d.contains("What people say: Happy birthday Anna!"));
    EXPECT_TRUE(d.contains("With music."));
    // Only the offered styles can be answered.
    const BrainAsk a = lookAsk(d, {"event-slideshow", "product-ad"});
    EXPECT_TRUE(a.grammar.contains("style ::= \"event-slideshow\" | \"product-ad\"")) << a.grammar.toStdString();
    EXPECT_FALSE(a.grammar.contains("\"social-ad\""));
    const LookChoice c = parseLook(
        R"({"why":": A birthday party.","style":"event-slideshow","colour":"warm","extra":"none","particles":"confetti","motion":"zoom"})",
        {"event-slideshow", "product-ad"});
    ASSERT_TRUE(c.valid);
    EXPECT_EQ(c.effects(), QStringList{"warm"});
    EXPECT_EQ(c.particles, "confetti");
    EXPECT_EQ(c.motion, "zoom");
    EXPECT_EQ(c.summary(), "warm colours, confetti, slow zoom");
    EXPECT_EQ(c.why, "A birthday party.");
    EXPECT_FALSE(parseLook(R"({"style":"social-ad"})", {"event-slideshow"}).valid) << "a style that was not offered";
    const LookChoice plain = parseLook(R"({"why":"x","style":"talk","colour":"none","extra":"none","particles":"none","motion":"none"})", {"talk"});
    EXPECT_TRUE(plain.valid);
    EXPECT_TRUE(plain.effects().isEmpty());
    EXPECT_TRUE(plain.summary().isEmpty());
}

TEST(Brain, TheModelChoosesTheStyle)
{
    const QString model = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    AiService ai;
    if (!QFileInfo::exists(model) || !ai.supportsChat())
        GTEST_SKIP() << "the brain model or the language model engine is not available";
    auto ask = [&](const QVector<ClipWords>& clips, const QString& said) {
        const QStringList styles{"event-slideshow", "product-ad"};
        const BrainAsk a = lookAsk(describeClips(clips, said, true, {}), styles);
        QElapsedTimer t;
        t.start();
        QString error;
        const QString answer = ai.chat(model, a.system, a.user, a.grammar, a.maxTokens, &error);
        std::cout << "[ perf ] look in " << t.elapsed() << " ms: " << answer.toStdString() << " " << error.toStdString() << std::endl;
        return parseLook(answer, styles);
    };
    QVector<ClipWords> party(4);
    party[0].shows = QStringList{"people at a party", "a birthday cake"};
    party[1].shows = QStringList{"friends having fun", "people at a party"};
    party[2].shows = QStringList{"a birthday cake", "a child"};
    party[3].shows = QStringList{"a family", "friends having fun"};
    for (ClipWords& c : party)
        c.seconds = 8, c.people = 3, c.quality = 0.7;
    const LookChoice p = ask(party, "Happy birthday! Make a wish!");
    ASSERT_TRUE(p.valid);
    EXPECT_EQ(p.style, "event-slideshow");
    QVector<ClipWords> shop(4);
    shop[0].shows = QStringList{"a product close-up", "cosmetics or makeup"};
    shop[1].shows = QStringList{"cosmetics or makeup", "a shop"};
    shop[2].shows = QStringList{"a product close-up", "jewellery"};
    shop[3].shows = QStringList{"a shop", "a product close-up"};
    for (ClipWords& c : shop)
        c.seconds = 6, c.people = 0, c.quality = 0.8;
    const LookChoice s = ask(shop, "");
    ASSERT_TRUE(s.valid);
    EXPECT_EQ(s.style, "product-ad");
}

TEST(Brain, AsksForTheStory)
{
    QVector<ClipWords> clips(5);
    clips[0].shows = QStringList{"a birthday cake"};
    clips[1].said = QStringLiteral("Say \"cheese\"!");
    const BrainAsk a = storyAsk(clips, storyKind("event-slideshow"));
    EXPECT_TRUE(a.user.contains("Clip 5")) << a.user.toStdString();
    EXPECT_TRUE(a.user.contains("a birthday cake"));
    EXPECT_TRUE(a.user.contains("says: \"Say 'cheese'!\"")) << "quotes in what is said cannot break the list";
    EXPECT_TRUE(a.user.contains("at most 1 clip(s) skip"));
    EXPECT_EQ(a.grammar.count("item"), 5 + 1) << "exactly one item per clip (and the rule)";
    EXPECT_TRUE(a.grammar.contains("\"skip\""));
    EXPECT_FALSE(storyAsk(QVector<ClipWords>(3), "event").grammar.contains("\"skip\"")) << "3 clips: all are needed";
    EXPECT_EQ(storyKind("product-ad"), "product");
    EXPECT_EQ(storyKind("social-ad Social"), "social");
    EXPECT_EQ(storyKind("event-slideshow Events"), "event");

    // A good answer: the brain's order, roles, key clips, one left out.
    StoryChoice c = parseStory(R"({"why":": A day at the beach.","story":[[3,"opening"],[1,"people"],[5,"skip"],[2,"action"],[4,"ending"]],"key":[2,4]})", 5);
    ASSERT_TRUE(c.valid);
    EXPECT_EQ(c.why, "A day at the beach.");
    ASSERT_EQ(c.items.size(), 4);
    EXPECT_EQ(c.items[0].clip, 2);
    EXPECT_EQ(c.items[0].role, StoryRole::Establishing);
    EXPECT_EQ(c.items[3].role, StoryRole::Ending);
    EXPECT_TRUE(c.items[2].key && c.items[3].key);
    EXPECT_FALSE(c.items[0].key);
    EXPECT_EQ(c.skipped, QVector<int>{4});
    // A repeated clip is used once; the forgotten one goes in before the end.
    c = parseStory(R"({"why":"x","story":[[1,"opening"],[2,"action"],[2,"action"],[4,"action"],[5,"ending"]],"key":[9]})", 5);
    ASSERT_TRUE(c.valid);
    ASSERT_EQ(c.items.size(), 5);
    EXPECT_EQ(c.items[3].clip, 2);
    EXPECT_EQ(c.items[4].clip, 4);
    // Too many left out: the last of them is kept after all.
    c = parseStory(R"({"why":"x","story":[[1,"opening"],[2,"skip"],[3,"skip"],[4,"action"],[5,"ending"]],"key":[1]})", 5);
    ASSERT_TRUE(c.valid);
    EXPECT_EQ(c.skipped, QVector<int>{1});
    EXPECT_EQ(c.items.size(), 4);
    // The opening goes first and the ending last, as their roles say.
    c = parseStory(R"({"why":"x","story":[[1,"detail"],[2,"opening"],[3,"ending"],[4,"action"]],"key":[1]})", 4);
    ASSERT_TRUE(c.valid);
    EXPECT_EQ(c.items.first().clip, 1);
    EXPECT_EQ(c.items.last().clip, 2);
    EXPECT_EQ(c.items[1].clip, 0);
    // Most clips forgotten, or no answer: the rules decide.
    EXPECT_FALSE(parseStory(R"({"why":"x","story":[[1,"opening"],[2,"ending"]],"key":[1]})", 5).valid);
    EXPECT_FALSE(parseStory("", 5).valid);
}

TEST(Brain, PlansStyleLookAndStoryInOneAnswer)
{
    QVector<ClipWords> clips(4);
    clips[0].shows = QStringList{"a beach"};
    const QStringList styles{"event-slideshow", "product-ad"};
    const BrainAsk a = planAsk(clips, styles, true, "Summer");
    EXPECT_TRUE(a.user.contains("Clip 4")) << a.user.toStdString();
    EXPECT_TRUE(a.user.contains("event-slideshow, product-ad"));
    EXPECT_TRUE(a.user.contains("Title: Summer"));
    EXPECT_TRUE(a.grammar.contains("\"product-ad\"")) << a.grammar.toStdString();
    EXPECT_EQ(a.grammar.count("item"), 4 + 1);
    const EditPlan p = parsePlan(R"({"why":"A sunny day at the sea.","style":"event-slideshow","colour":"warm","extra":"none","particles":"none","motion":"zoom","story":[[2,"opening"],[1,"people"],[3,"skip"],[4,"ending"]],"key":[1]})",
                                 styles, 4);
    ASSERT_TRUE(p.valid);
    EXPECT_EQ(p.look.style, "event-slideshow");
    EXPECT_EQ(p.look.colour, "warm");
    ASSERT_TRUE(p.story.valid);
    EXPECT_EQ(p.story.items.size(), 3);
    EXPECT_EQ(p.story.why, "A sunny day at the sea.");
    EXPECT_FALSE(parsePlan(R"({"why":"x","style":"talk"})", styles, 4).valid) << "a style that was not offered";

    // The planned story, for the clips used in the end.
    const QStringList planned{"a", "b", "c", "d"};
    StoryChoice s = storyFor(p.story, planned, {"a", "b", "c", "d"});
    ASSERT_TRUE(s.valid);
    EXPECT_EQ(s.items[0].clip, 1);
    EXPECT_EQ(s.skipped, QVector<int>{2});
    // "b" left out as a duplicate before the story, "e" is new: before the end.
    s = storyFor(p.story, planned, {"a", "c", "d", "e"});
    ASSERT_TRUE(s.valid);
    QStringList order;
    for (const StoryChoice::Item& it : s.items)
        order << QStringList{"a", "c", "d", "e"}[it.clip];
    EXPECT_EQ(order, (QStringList{"a", "e", "d"}));
    EXPECT_EQ(s.skipped, QVector<int>{1}) << "c is still left out";
    EXPECT_FALSE(storyFor(StoryChoice{}, planned, planned).valid);
}

TEST(Brain, TheModelPlansTheEdit)
{
    const QString model = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    AiService ai;
    if (!QFileInfo::exists(model) || !ai.supportsChat())
        GTEST_SKIP() << "the brain model or the language model engine is not available";
    QVector<ClipWords> clips(6);
    clips[0].shows = QStringList{"a birthday cake", "a child"}, clips[0].people = 1, clips[0].motion = 0.1;
    clips[1].shows = QStringList{"friends having fun", "people at a party"}, clips[1].people = 4, clips[1].smiles = true,
    clips[1].motion = 0.6;
    clips[2].shows = QStringList{"a room inside a house", "people at a party"}, clips[2].people = 0, clips[2].motion = 0.1;
    clips[3].shows = QStringList{"a family", "people at a party"}, clips[3].people = 6, clips[3].smiles = true,
    clips[3].motion = 0.1, clips[3].said = QStringLiteral("Thank you all for coming, goodbye!");
    clips[4].shows = QStringList{"a child", "a birthday cake"}, clips[4].people = 1, clips[4].motion = 0.5,
    clips[4].said = QStringLiteral("Make a wish! Blow out the candles!");
    clips[5].shows = QStringList{"friends having fun", "people at a party"}, clips[5].people = 4, clips[5].smiles = true,
    clips[5].motion = 0.6;
    for (ClipWords& c : clips)
        c.seconds = 8, c.quality = 0.7;
    const QStringList styles{"event-slideshow", "product-ad"};
    const BrainAsk a = planAsk(clips, styles, true, "Mia's 6th birthday");
    QTemporaryDir states;
    ai.setChatStateDir(states.path()); // the read instructions are kept on disk
    QElapsedTimer t;
    t.start();
    QString error;
    const QString answer = ai.chat(model, a.system, a.user, a.grammar, a.maxTokens, &error);
    std::cout << "[ perf ] style, look and story in " << t.elapsed() << " ms: " << answer.toStdString() << " "
              << error.toStdString() << std::endl;
    EXPECT_EQ(QDir(states.path()).entryList({"*.state"}, QDir::Files).size(), 1) << "the instructions are kept";
    for (const QFileInfo& f : QDir(states.path()).entryInfoList({"*.state"}, QDir::Files))
        std::cout << "[ info ] kept instructions: " << f.size() / (1024 * 1024) << " MB" << std::endl;
    // As after a restart: the model loads again, the instructions come from disk.
    ai.releaseModels();
    t.restart();
    const QString again = ai.chat(model, a.system, a.user, a.grammar, a.maxTokens, &error);
    std::cout << "[ perf ] again, after a restart (model load included): " << t.elapsed() << " ms" << std::endl;
    EXPECT_EQ(again, answer) << "the kept instructions give the same answer";
    const EditPlan p = parsePlan(answer, styles, 6);
    ASSERT_TRUE(p.valid);
    EXPECT_EQ(p.look.style, "event-slideshow");
    ASSERT_TRUE(p.story.valid);
    EXPECT_EQ(p.story.items.size() + p.story.skipped.size(), 6);
    QVector<int> order;
    for (const StoryChoice::Item& it : p.story.items)
        order << it.clip;
    EXPECT_NE(order.first(), 3) << "the goodbye does not open the video";
    if (order.contains(3) && order.contains(4))
        EXPECT_LT(order.indexOf(4), order.indexOf(3)) << "the candles come before the goodbye";
}

TEST(Brain, TheModelTellsTheStory)
{
    const QString model = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    AiService ai;
    if (!QFileInfo::exists(model) || !ai.supportsChat())
        GTEST_SKIP() << "the brain model or the language model engine is not available";
    // A birthday, given in a muddled order.
    QVector<ClipWords> clips(6);
    clips[0].shows = QStringList{"a birthday cake", "a child"}, clips[0].people = 1, clips[0].motion = 0.1;
    clips[1].shows = QStringList{"friends having fun", "people at a party"}, clips[1].people = 4, clips[1].smiles = true,
    clips[1].motion = 0.6;
    clips[2].shows = QStringList{"a room inside a house", "people at a party"}, clips[2].people = 0, clips[2].motion = 0.1;
    clips[3].shows = QStringList{"a family", "people at a party"}, clips[3].people = 6, clips[3].smiles = true,
    clips[3].motion = 0.1, clips[3].said = QStringLiteral("Thank you all for coming, goodbye!");
    clips[4].shows = QStringList{"a child", "a birthday cake"}, clips[4].people = 1, clips[4].motion = 0.5,
    clips[4].said = QStringLiteral("Make a wish! Blow out the candles!");
    clips[5].shows = QStringList{"friends having fun", "people at a party"}, clips[5].people = 4, clips[5].smiles = true,
    clips[5].motion = 0.6;
    for (ClipWords& c : clips)
        c.seconds = 8, c.quality = 0.7;
    const BrainAsk a = storyAsk(clips, "event", "Mia's 6th birthday");
    QElapsedTimer t;
    t.start();
    QString error;
    const QString answer = ai.chat(model, a.system, a.user, a.grammar, a.maxTokens, &error);
    std::cout << "[ perf ] story in " << t.elapsed() << " ms: " << answer.toStdString() << " " << error.toStdString() << std::endl;
    const StoryChoice c = parseStory(answer, 6);
    ASSERT_TRUE(c.valid);
    EXPECT_EQ(c.items.size() + c.skipped.size(), 6);
    EXPECT_LE(c.skipped.size(), 2);
    QVector<int> order;
    for (const StoryChoice::Item& it : c.items)
        order << it.clip;
    EXPECT_NE(order.first(), 3) << "the goodbye does not open the video";
    EXPECT_NE(order.last(), 2) << "the empty room does not end it";
    if (order.contains(3) && order.contains(4))
        EXPECT_LT(order.indexOf(4), order.indexOf(3)) << "the candles come before the goodbye";
}

// A real video edited by style (speech off): the brain chooses it and its look.
TEST(MainWindow, TheBrainChoosesTheLook)
{
    const QString file = qEnvironmentVariable("MF_REAL_VOICE");
    const QString brain = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    const QString clip = QStringLiteral("D:/devtools/models/clip/vision_model_quantized.onnx");
    if (file.isEmpty() || !QFileInfo::exists(file) || !QFileInfo::exists(brain) || !QFileInfo::exists(clip))
        GTEST_SKIP() << "set MF_REAL_VOICE to a real video (and have the brain and CLIP models)";
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().supportsChat())
        GTEST_SKIP() << "no language model engine";
    const QString beforeBrain = AppSettings::global()->aiModelPath("qwen3.5-4b");
    const QString beforeClip = AppSettings::global()->aiModelPath("clip");
    AppSettings::global()->setAiModelPath("qwen3.5-4b", brain);
    AppSettings::global()->setAiModelPath("clip", clip);
    static QStringList logged;
    logged.clear();
    static QtMessageHandler previous = nullptr;
    previous = qInstallMessageHandler([](QtMsgType t, const QMessageLogContext& c, const QString& m) {
        if (m.startsWith("Auto Edit"))
            logged << m;
        if (previous)
            previous(t, c, m);
    });
    AutoEditRequest r;
    r.files = {file};
    r.speech = false;
    r.format = 1;
    r.showEditing = false;
    const bool ok = w.autoEdit(r);
    qInstallMessageHandler(previous);
    for (const QString& l : logged)
        std::cout << "[ log  ] " << l.toStdString() << std::endl;
    ASSERT_TRUE(ok);
    EXPECT_TRUE(std::any_of(logged.begin(), logged.end(), [](const QString& l) { return l.contains("look chosen"); }));
    EXPECT_TRUE(std::any_of(logged.begin(), logged.end(), [](const QString& l) { return l.contains("the AI:"); }));
    AppSettings::global()->setAiModelPath("qwen3.5-4b", beforeBrain);
    AppSettings::global()->setAiModelPath("clip", beforeClip);
    QFile::remove(w.project()->filePath());
}

// Photos edited by Auto Edit: the brain plans their story.
TEST(MainWindow, TheBrainTellsTheStory)
{
    const QString samples = QStringLiteral("D:/devtools/opencv-4.14.0/opencv/sources/samples/data/");
    const QString brain = QStringLiteral("D:/devtools/models/qwen3.5-4b/Qwen3.5-4B-Q4_K_M.gguf");
    const QString clip = QStringLiteral("D:/devtools/models/clip/vision_model_quantized.onnx");
    QStringList files;
    for (const char* f : {"building.jpg", "fruits.jpg", "lena.jpg", "home.jpg", "messi5.jpg"})
        files << samples + QLatin1String(f);
    if (!QFileInfo::exists(brain) || !QFileInfo::exists(clip) || !QFileInfo::exists(files.last()))
        GTEST_SKIP() << "the brain and CLIP models (and OpenCV's sample photos) are needed";
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().supportsChat())
        GTEST_SKIP() << "no language model engine";
    const QString beforeBrain = AppSettings::global()->aiModelPath("qwen3.5-4b");
    const QString beforeClip = AppSettings::global()->aiModelPath("clip");
    AppSettings::global()->setAiModelPath("qwen3.5-4b", brain);
    AppSettings::global()->setAiModelPath("clip", clip);
    static QStringList logged;
    logged.clear();
    static QtMessageHandler previous = nullptr;
    previous = qInstallMessageHandler([](QtMsgType t, const QMessageLogContext& c, const QString& m) {
        if (m.startsWith("Auto Edit") || m.startsWith("Story"))
            logged << m;
        if (previous)
            previous(t, c, m);
    });
    AutoEditRequest r;
    r.files = files;
    r.speech = false;
    r.format = 1;
    r.showEditing = false;
    const bool ok = w.autoEdit(r);
    qInstallMessageHandler(previous);
    for (const QString& l : logged)
        std::cout << "[ log  ] " << l.toStdString() << std::endl;
    ASSERT_TRUE(ok);
    EXPECT_TRUE(std::any_of(logged.begin(), logged.end(), [](const QString& l) { return l.startsWith("Story by the brain:"); }));
    EXPECT_TRUE(std::any_of(logged.begin(), logged.end(), [](const QString& l) { return l.contains("brain: plan in"); }))
        << "style, look and story in one question";
    EXPECT_FALSE(std::any_of(logged.begin(), logged.end(), [](const QString& l) { return l.contains("brain: story in"); }))
        << "no second question";
    int used = 0;
    for (const Track& t : w.project()->timeline()->tracks())
        if (t.type == TrackType::Video)
            for (const Clip& c : t.clips)
                used += c.kind == ClipKind::Media;
    EXPECT_GE(used, 4) << "at most one photo left out";
    AppSettings::global()->setAiModelPath("qwen3.5-4b", beforeBrain);
    AppSettings::global()->setAiModelPath("clip", beforeClip);
    QFile::remove(w.project()->filePath());
}
