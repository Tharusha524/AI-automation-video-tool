// Sinhala voice-over text normalisation: numbers, money, dates, phones,
// English words read by the same voice.
#include "AiService.h"
#include "SpeechText.h"
#include "TextTokenizers.h"

#include <QDir>
#include <QFileInfo>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
std::string str(const QString& s) { return s.toStdString(); }
} // namespace

TEST(SpeechText, SinhalaNumberWords)
{
    const QList<std::pair<qint64, QString>> cases = {
        {0, "binduva"}, {7, "hata"}, {10, "dahaya"}, {15, "pahaḷova"}, {21, "visieka"}, {30, "tiha"},
        {45, "hataḷispaha"}, {99, "anūnavaya"}, {100, "siyaya"}, {125, "ekasiya visipaha"}, {500, "pansiyaya"},
        {1000, "ekdahasa"}, {1500, "ekdahas pansiyaya"}, {2024, "dedahas visihatara"}, {25000, "visipandahasa"},
        {150000, "ekasiya panas dahasa"}, {2000000, "miliyana deka"},
        {3456789, "miliyana tuna hārasiya panashaya dahas hatsiya asūnavaya"}};
    for (const auto& [n, words] : cases)
        EXPECT_EQ(str(sinhalaNumber(n)), str(words)) << n;
}

TEST(SpeechText, NumbersMoneyDatesPhones)
{
    const QList<std::pair<QString, QString>> cases = {
        {"Rs. 1,500", "rupiyal ekdahas pansiyaya"},
        {"රු. 250.50", "rupiyal desiya panaha śata panaha"},
        {"$20", "ḍolar vissa"},
        {"25%", "siyayaṭa visipaha"},
        {"2.5", "deka daśama paha"},
        {"077 123 4567", "binduva hata hata, eka deka tuna, hatara paha haya hata"},
        {"0771234567", "binduva hata hata, eka deka tuna, hatara paha haya hata"},
        {"+94 77 123 4567", "plus, navaya hatara, hata hata, eka deka tuna, hatara paha haya hata"},
        {"2024-05-12", "dedahas visihatara mæyi doḷaha"},
        {"12/05/2024", "dedahas visihatara mæyi doḷaha"},
        {"10:30", "dahayayi tihayi"},
        {"21st", "visieka veni"},
        {"007", "binduva binduva hata"},
    };
    for (const auto& [in, out] : cases)
        EXPECT_EQ(str(normalizeForSinhalaVoice(in, nullptr)), str(out)) << str(in);
    // A phone number is never read as one big number, and vice versa.
    EXPECT_EQ(str(normalizeForSinhalaVoice("2024", nullptr)), "dedahas visihatara");
}

TEST(SpeechText, EnglishWordsBySameVoice)
{
    const EnglishPronouncer* en = englishPronouncer();
    ASSERT_TRUE(en) << "built-in pronunciation dictionary";
    EXPECT_GT(en->size(), 100000);
    EXPECT_EQ(str(en->romanize("today")), "ṭaḍē");
    EXPECT_EQ(str(en->romanize("shopping")), "śāping");
    EXPECT_EQ(str(en->romanize("video")), "viḍīyō") << "glide between vowels, as in වීඩියෝ";
    EXPECT_EQ(str(en->romanize("XQZ")), "eks kyū ised") << "unknown acronym spelled";
    // Mixed sentence: Sinhala stays, English is said by the Sinhala voice.
    EXPECT_EQ(str(normalizeForSinhalaVoice(QStringLiteral("මම today shopping යනවා"), en)),
              str(QStringLiteral("මම ṭaḍē śāping යනවා")));
    // Number words made above are not touched by the English step.
    EXPECT_EQ(str(normalizeForSinhalaVoice("Rs. 500 today", en)), "rupiyal pansiyaya ṭaḍē");

    // Everything the normaliser writes is sayable by the voice.
    const QString voiceJson = QStringLiteral("D:/devtools/models/voice-si-roshan/voice.json");
    if (!QFileInfo::exists(voiceJson))
        GTEST_SKIP() << "voice not installed";
    VitsVoice v;
    ASSERT_TRUE(v.load(voiceJson));
    const QString text = QStringLiteral("අද මිල Rs. 2,500 යි, 25% අඩුයි! Call 077 123 4567 today.");
    const QString spoken = normalizeForSinhalaVoice(text, en);
    std::cout << "[ info ] " << str(v.romanize(spoken)) << std::endl;
    const QString roman = v.romanize(spoken).toLower();
    int unsayable = 0;
    for (QChar c : roman)
        if (!c.isSpace() && v.ids(QString(c)).size() < 2)
            ++unsayable;
    EXPECT_EQ(unsayable, 0) << str(roman);
}

TEST(SpeechText, SentencesKeepNumbersAndAbbreviations)
{
    const QStringList s = VitsVoice::sentences(QStringLiteral("මිල Rs. 500 යි. එය 2.5% ක් වැඩියි!! Dr. Silva එනවා\nහෙට 10.30 ට"));
    ASSERT_EQ(s.size(), 4) << str(s.join(" | "));
    EXPECT_EQ(str(s[0]), str(QStringLiteral("මිල Rs. 500 යි.")));
    EXPECT_EQ(str(s[1]), str(QStringLiteral("එය 2.5% ක් වැඩියි!!")));
    EXPECT_EQ(str(s[2]), str(QStringLiteral("Dr. Silva එනවා")));
}

TEST(AiPlugin, SinhalaVoiceReadsNumbersAndEnglish)
{
    AiService ai;
    const QString dir = QStringLiteral("D:/devtools/models/voice-si-sanuki");
    if (!ai.supportsSpeech() || !QFileInfo::exists(QDir(dir).filePath("model.onnx")))
        GTEST_SKIP() << "AI plugin or Sinhala voice not available";
    const AiService::Speech plain = ai.speak(dir, QStringLiteral("මිල යි."), 1.0);
    const AiService::Speech withNumber = ai.speak(dir, QStringLiteral("මිල රු. 2,500 යි. Thank you!"), 1.0);
    ASSERT_TRUE(plain.ok && withNumber.ok) << str(withNumber.error);
    // Before: the digits and English were silent; now they are spoken.
    EXPECT_GT(withNumber.samples.size(), plain.samples.size() * 2);
    ASSERT_EQ(withNumber.lines.size(), 2);
    EXPECT_EQ(str(withNumber.lines[0].text), str(QStringLiteral("මිල රු. 2,500 යි."))) << "subtitles keep the original text";
    // Digits only: spoken now (was an error before).
    EXPECT_TRUE(ai.speak(dir, "12345", 1.0).ok);
}
