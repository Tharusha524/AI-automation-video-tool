// Translation pipeline: protected names / numbers, glossary, memory (with the
// user's corrections), sentences split over subtitle lines.
#include "AiService.h"
#include "AppSettings.h"
#include "LayerContent.h"
#include "MainWindow.h"
#include "Project.h"
#include "TimelineCommands.h"
#include "TranslationPipeline.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
std::string str(const QString& s) { return s.toStdString(); }

// A stand-in for the model: "translates" by upper-casing (codes survive),
// drops ending ? / !, and records what it was asked.
struct FakeMachine {
    QStringList asked;
    QStringList operator()(const QStringList& in)
    {
        asked << in;
        QStringList out;
        for (QString s : in) {
            s = s.toUpper();
            while (s.endsWith(QLatin1Char('?')) || s.endsWith(QLatin1Char('!')))
                s.chop(1);
            s.replace(QLatin1String("ZZ1"), QLatin1String("zz 1")); // the model may add a space / change case
            out << s;
        }
        return out;
    }
};
} // namespace

TEST(Translation, ProtectsNamesNumbersAndLinks)
{
    FakeMachine m;
    Glossary g;
    g.terms << GlossaryTerm{"MotionForge", "", {}, {}} << GlossaryTerm{"offer", QStringLiteral("දීමනාව"), {}, {}};
    const TranslatedLines r = translateLines(
        {"Visit www.example.lk or call 077 123 4567!", "MotionForge has a special offer for you?"}, {}, "en", "si", g,
        nullptr, std::ref(m));
    ASSERT_EQ(r.lines.size(), 2);
    for (const QString& asked : m.asked) {
        EXPECT_FALSE(asked.contains("example")) << str(asked);
        EXPECT_FALSE(asked.contains("077")) << str(asked);
        EXPECT_FALSE(asked.contains("MotionForge")) << str(asked);
    }
    EXPECT_EQ(str(r.lines[0]), "VISIT www.example.lk OR CALL 077 123 4567!") << "links and phone numbers come back unchanged; ! kept";
    EXPECT_TRUE(r.lines[1].contains("MotionForge")) << "kept as it is";
    EXPECT_TRUE(r.lines[1].contains(QStringLiteral("දීමනාව"))) << "glossary translation used";
    EXPECT_TRUE(r.lines[1].endsWith('?'));
}

TEST(Translation, MemoryAndCorrections)
{
    FakeMachine m;
    TranslationMemory mem;
    const QStringList lines = {"Hello everyone.", "Thank you for watching."};
    TranslatedLines r = translateLines(lines, {}, "en", "si", {}, &mem, std::ref(m));
    EXPECT_EQ(r.machine, 2);
    EXPECT_EQ(mem.size(), 2);
    // Again: from the memory, the model isn't asked.
    m.asked.clear();
    r = translateLines(lines, {}, "en", "si", {}, &mem, std::ref(m));
    EXPECT_EQ(r.fromMemory, 2);
    EXPECT_TRUE(m.asked.isEmpty());
    // The user's correction wins, also over later machine results.
    mem.add("en", "si", "Hello everyone.", QStringLiteral("ආයුබෝවන් සැමට!"), true);
    mem.add("en", "si", "Hello everyone.", "MACHINE", false);
    r = translateLines(lines, {}, "en", "si", {}, &mem, std::ref(m));
    EXPECT_EQ(str(r.lines[0]), str(QStringLiteral("ආයුබෝවන් සැමට!")));
    // Saved and loaded.
    QTemporaryDir dir;
    ASSERT_TRUE(mem.save(dir.filePath("m.json")));
    TranslationMemory back;
    ASSERT_TRUE(back.load(dir.filePath("m.json")));
    EXPECT_EQ(str(back.lookup("en", "si", "  hello   EVERYONE. ")), str(QStringLiteral("ආයුබෝවන් සැමට!")))
        << "spacing and case don't matter";
}

TEST(Translation, SentencesSplitOverLines)
{
    FakeMachine m;
    const QStringList lines = {"This sentence is long and", "it continues on the next line.", "A new one."};
    TranslatedLines r = translateLines(lines, {0.2, 0.3, 9}, "en", "si", {}, nullptr, std::ref(m));
    ASSERT_EQ(m.asked.size(), 2) << "the first two lines are one sentence";
    EXPECT_EQ(str(m.asked[0]), "This sentence is long and it continues on the next line.");
    ASSERT_EQ(r.lines.size(), 3);
    EXPECT_FALSE(r.lines[0].isEmpty());
    EXPECT_FALSE(r.lines[1].isEmpty());
    EXPECT_EQ(str(r.lines[0] + " " + r.lines[1]), "THIS SENTENCE IS LONG AND IT CONTINUES ON THE NEXT LINE.");
    // Far apart in time: separate.
    m.asked.clear();
    translateLines(lines, {3.0, 0.3, 9}, "en", "si", {}, nullptr, std::ref(m));
    EXPECT_EQ(m.asked.size(), 3);
}

TEST(Translation, RealModelAndLearningFromCorrections)
{
    const QString mt = QStringLiteral("D:/devtools/models/m2m100");
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    if (!w.ai().supportsTranslation() || !QFileInfo::exists(QDir(mt).filePath("decoder.onnx")))
        GTEST_SKIP() << "AI plugin or translation model not available";
    ASSERT_TRUE(w.newProject(ProjectSettings{}, QDir(dir.path()).filePath("Tr.mfproj")));
    // Glossary: keep the brand.
    Glossary g;
    g.terms << GlossaryTerm{"Motion Forge", "", {}, {}};
    ASSERT_TRUE(g.save(w.translationFile("glossary.json")));
    const QString srt = QDir(dir.path()).filePath("en.srt");
    QFile f(srt);
    ASSERT_TRUE(f.open(QIODevice::WriteOnly));
    f.write("1\n00:00:01,000 --> 00:00:03,000\nMotion Forge makes videos in 2 minutes.\n\n"
            "2\n00:00:03,500 --> 00:00:05,000\nThank you for watching.\n");
    f.close();
    ASSERT_EQ(w.importSubtitles(srt), 2);
    ASSERT_EQ(w.translateSubtitles(mt, "en", "si", true), 2);
    auto translated = [&] {
        QVector<Clip> out;
        for (const Track& t : w.project()->timeline()->tracks())
            if (t.name.contains("Sinhala") && !t.hidden)
                for (const Clip& c : t.clips)
                    out << c;
        return out;
    };
    QVector<Clip> si = translated();
    ASSERT_EQ(si.size(), 2);
    const QString first = TextStyle::fromJson(si[0].content).text;
    std::cout << "[ info ] " << str(first) << std::endl;
    EXPECT_TRUE(first.contains("Motion Forge")) << "brand kept: " << str(first);
    EXPECT_TRUE(first.contains("2")) << "number kept";
    // The user corrects line 2; the next translation reuses the correction.
    const QString fixedText = QStringLiteral("නැරඹීමට ස්තුතියි!");
    timeline_ops::updateClip(*w.project(), si[1].id, [&](Clip& c) {
        TextStyle ts = TextStyle::fromJson(c.content);
        ts.text = fixedText;
        QJsonObject content = ts.toJson();
        content[kSubtitleKey] = true;
        content["mtSource"] = c.content.value("mtSource");
        c.content = content;
    }, "fix");
    ASSERT_EQ(w.translateSubtitles(mt, "en", "si", true), 2);
    si = translated();
    ASSERT_GE(si.size(), 2);
    EXPECT_EQ(str(TextStyle::fromJson(si.last().content).text), str(fixedText)) << "the correction is remembered";
}
