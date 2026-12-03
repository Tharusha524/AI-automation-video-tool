// Auto Edit: speech-aware cutting, captions, and the step-by-step show with many clips.
#include "AiService.h"
#include "AppSettings.h"
#include "ClipAnalysis.h"
#include "AutoEditShow.h"
#include "LayerContent.h"
#include "MainWindow.h"
#include "MediaLibraryPanel.h"
#include "Project.h"
#include "SpeechCuts.h"
#include "TalkEdit.h"
#include "EditWishes.h"
#include "UndoStack.h"
#include "Subtitles.h"
#include "TemplateEngine.h"
#include "TemplateWizard.h"
#include "TestMedia.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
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
    EXPECT_EQ(kinds("put text behind them"), QVector<K>{K::NotYet});
    EXPECT_EQ(kinds("change the background to a beach"), QVector<K>{K::NotYet});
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
