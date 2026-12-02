#include "SpeechText.h"

#include <QFile>
#include <QRegularExpression>

#include <functional>

namespace mf {

namespace {

// ------------------------------------------------------------ English -> voice letters
// ARPAbet phonemes as heard in Sinhala speech (English t/d are retroflex to
// Sinhala ears; z/zh become s/ś; w becomes v).
QString phoneme(const QString& p)
{
    static const QHash<QString, QString> m = {
        {"AA", "ā"}, {"AE", "æ"}, {"AH", "a"}, {"AO", "ō"}, {"AW", "av"}, {"AY", "ai"}, {"EH", "e"}, {"ER", "ar"},
        {"EY", "ē"}, {"IH", "i"}, {"IY", "ī"}, {"OW", "ō"}, {"OY", "oy"}, {"UH", "u"}, {"UW", "ū"},
        {"B", "b"}, {"CH", "c"}, {"D", "ḍ"}, {"DH", "d"}, {"F", "f"}, {"G", "g"}, {"HH", "h"}, {"JH", "j"},
        {"K", "k"}, {"L", "l"}, {"M", "m"}, {"N", "n"}, {"NG", "ng"}, {"P", "p"}, {"R", "r"}, {"S", "s"},
        {"SH", "ś"}, {"T", "ṭ"}, {"TH", "t"}, {"V", "v"}, {"W", "v"}, {"Y", "y"}, {"Z", "s"}, {"ZH", "ś"}};
    QString base = p;
    while (!base.isEmpty() && base.back().isDigit())
        base.chop(1); // stress marks
    return m.value(base);
}

bool isVowelLetter(QChar c)
{
    static const QString v = QStringLiteral("aeiouæāēīōūǣ");
    return v.contains(c);
}

// Between two vowels Sinhala speech puts a glide: "viḍīō" -> "viḍīyō".
QString addGlides(const QStringList& parts)
{
    QString out;
    for (const QString& p : parts) {
        if (p.isEmpty())
            continue;
        if (!out.isEmpty() && isVowelLetter(out.back()) && isVowelLetter(p.front())) {
            const QChar last = out.back();
            out += (last == QLatin1Char('u') || last == QChar(0x016B) || last == QLatin1Char('o') || last == QChar(0x014D))
                       ? QLatin1Char('v')
                       : QLatin1Char('y');
        }
        out += p;
    }
    return out;
}

QString spellLetters(const QString& word)
{
    static const QHash<QChar, QString> names = {
        {'a', "ē"}, {'b', "bī"}, {'c', "sī"}, {'d', "ḍī"}, {'e', "ī"}, {'f', "ef"}, {'g', "jī"}, {'h', "ec"},
        {'i', "ai"}, {'j', "jē"}, {'k', "kē"}, {'l', "el"}, {'m', "em"}, {'n', "en"}, {'o', "ō"}, {'p', "pī"},
        {'q', "kyū"}, {'r', "ār"}, {'s', "es"}, {'t', "ṭī"}, {'u', "yū"}, {'v', "vī"}, {'w', "ḍabalyū"},
        {'x', "eks"}, {'y', "vai"}, {'z', "ised"}};
    QStringList out;
    for (QChar c : word.toLower())
        if (names.contains(c))
            out << names.value(c);
    return out.join(QLatin1Char(' '));
}

// A word the dictionary doesn't know: read it roughly as written.
QString soundOut(const QString& word)
{
    QString w = word.toLower();
    w.replace(QLatin1String("sh"), QStringLiteral("ś"));
    w.replace(QLatin1String("ch"), QStringLiteral("c"));
    w.replace(QLatin1String("th"), QStringLiteral("t"));
    w.replace(QLatin1String("ph"), QStringLiteral("f"));
    w.replace(QLatin1String("ee"), QStringLiteral("ī"));
    w.replace(QLatin1String("oo"), QStringLiteral("ū"));
    w.replace(QLatin1Char('w'), QLatin1Char('v'));
    w.replace(QLatin1Char('z'), QLatin1Char('s'));
    w.replace(QLatin1Char('q'), QLatin1Char('k'));
    w.replace(QLatin1Char('x'), QStringLiteral("ks"));
    w.replace(QLatin1Char('t'), QStringLiteral("ṭ"));
    w.replace(QLatin1Char('d'), QStringLiteral("ḍ"));
    return w;
}

// ------------------------------------------------------------ Sinhala numbers
const char* const kUnits[10] = {"binduva", "eka", "deka", "tuna", "hatara", "paha", "haya", "hata", "aṭa", "navaya"};
const char* const kTeens[10] = {"dahaya", "ekoḷaha", "doḷaha", "dahatuna", "dāhatara",
                                "pahaḷova", "dāsaya", "dāhata", "dahaaṭa", "dahanavaya"};
const char* const kTens[10] = {"", "", "vissa", "tiha", "hataḷiha", "panaha", "hæṭa", "hættǣva", "asūva", "anūva"};
const char* const kTensPre[10] = {"", "", "visi", "tis", "hataḷis", "panas", "hæṭa", "hættǣ", "asū", "anū"};
// Combining forms (before "siya" / "dahas").
const char* const kUnitPre[10] = {"", "ek", "de", "tun", "hāra", "pan", "haya", "hat", "aṭa", "nava"};
const char* const kTeenPre[10] = {"dasa", "ekoḷos", "doḷos", "dahatun", "dāhatara",
                                  "pahaḷos", "dāsaya", "dāhat", "dahaaṭa", "dahanava"};

QString u8(const char* s) { return QString::fromUtf8(s); }

QString below100(int n)
{
    if (n < 10)
        return u8(kUnits[n]);
    if (n < 20)
        return u8(kTeens[n - 10]);
    const int t = n / 10, u = n % 10;
    return u == 0 ? u8(kTens[t]) : u8(kTensPre[t]) + u8(kUnits[u]);
}

QString pre100(int n) // 1..99, combining form
{
    if (n < 10)
        return u8(kUnitPre[n]);
    if (n < 20)
        return u8(kTeenPre[n - 10]);
    const int t = n / 10, u = n % 10;
    return u == 0 ? u8(kTensPre[t]) : u8(kTensPre[t]) + u8(kUnitPre[u]);
}

QString hundredsPre(int h) { return h == 1 ? QStringLiteral("ekasiya") : u8(kUnitPre[h]) + QStringLiteral("siya"); }
QString hundreds(int h) { return h == 1 ? QStringLiteral("siyaya") : u8(kUnitPre[h]) + QStringLiteral("siyaya"); }

QString below1000(int n)
{
    const int h = n / 100, r = n % 100;
    if (h == 0)
        return below100(r);
    if (r == 0)
        return hundreds(h);
    return hundredsPre(h) + QLatin1Char(' ') + below100(r);
}

// 1..999 as a multiplier ("... dahas", "... miliyana").
QString pre1000(int n)
{
    const int h = n / 100, r = n % 100;
    if (h == 0)
        return pre100(r);
    return hundredsPre(h) + (r ? QLatin1Char(' ') + pre100(r) : QString());
}

QString digitsOneByOne(const QString& digits)
{
    QStringList out;
    for (QChar c : digits)
        if (c.isDigit())
            out << u8(kUnits[c.digitValue()]);
    return out.join(QLatin1Char(' '));
}

QString monthName(int m)
{
    static const char* const names[12] = {"janavāri", "pebaravāri", "mārtu", "aprēl", "mæyi", "jūni",
                                          "jūli", "agōstu", "sæptæmbar", "okṭōbar", "novæmbar", "desæmbar"};
    return m >= 1 && m <= 12 ? u8(names[m - 1]) : QString();
}

QString numberWord(const QString& digits) { return sinhalaNumber(QString(digits).remove(QLatin1Char(',')).toLongLong()); }

} // namespace

QString sinhalaNumber(qint64 n)
{
    if (n < 0)
        return QStringLiteral("ṛṇa ") + sinhalaNumber(-n);
    if (n < 1000)
        return below1000(int(n));
    QStringList parts;
    const qint64 billions = n / 1000000000, millions = n / 1000000 % 1000, thousands = n / 1000 % 1000, rest = n % 1000;
    if (billions)
        parts << QStringLiteral("biliyana ") + (billions < 1000 ? below1000(int(billions)) : sinhalaNumber(billions));
    if (millions)
        parts << QStringLiteral("miliyana ") + below1000(int(millions));
    if (thousands) {
        const QString k = thousands == 1 ? QStringLiteral("ek") : pre1000(int(thousands));
        const bool joined = thousands < 100;
        parts << k + (joined ? QString() : QStringLiteral(" ")) + (rest ? QStringLiteral("dahas") : QStringLiteral("dahasa"));
    }
    if (rest)
        parts << below1000(int(rest));
    return parts.join(QLatin1Char(' '));
}

bool EnglishPronouncer::load(const QString& path, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Cannot open %1").arg(path);
        return false;
    }
    m_dict.clear();
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        const int sp = line.indexOf(QLatin1Char(' '));
        if (sp <= 0 || line.startsWith(QLatin1String(";;;")))
            continue;
        const QString word = line.left(sp);
        if (word.contains(QLatin1Char('('))) // alternative pronunciations: keep the first
            continue;
        QString phon = line.mid(sp + 1);
        const int hash = phon.indexOf(QLatin1Char('#'));
        if (hash >= 0)
            phon.truncate(hash);
        QStringList parts;
        for (const QString& p : phon.split(QLatin1Char(' '), Qt::SkipEmptyParts))
            parts << phoneme(p);
        m_dict.insert(word, addGlides(parts));
    }
    return !m_dict.isEmpty();
}

QString EnglishPronouncer::romanize(const QString& word) const
{
    const QString w = word.toLower();
    const auto it = m_dict.constFind(w);
    if (it != m_dict.constEnd())
        return *it;
    // Acronyms (TV, USA, MLS) are spelled out.
    if (word.size() <= 5 && word == word.toUpper())
        return spellLetters(word);
    return soundOut(word);
}

QString normalizeForSinhalaVoice(const QString& input, const EnglishPronouncer* en)
{
    QString s = input;
    auto replaceAll = [&](const QRegularExpression& re, const std::function<QString(const QRegularExpressionMatch&)>& fn) {
        QString out;
        qsizetype last = 0;
        auto it = re.globalMatch(s);
        while (it.hasNext()) {
            const auto m = it.next();
            out += s.mid(last, m.capturedStart() - last);
            // Already converted text is marked so later steps leave it alone.
            out += QChar(0xE000) + fn(m) + QChar(0xE001);
            last = m.capturedEnd();
        }
        out += s.mid(last);
        s = out;
    };
    // Phone numbers: digit by digit, in their groups ("077 123 4567", "+94 77 123 4567", "0112345678").
    static const QRegularExpression phone(QStringLiteral(R"((?<![\d.,])(\+94[\s-]?\d{2}[\s-]?\d{3}[\s-]?\d{4}|0\d{2}[\s-]?\d{3}[\s-]?\d{4}|0\d{9})(?![\d.,]))"));
    replaceAll(phone, [](const QRegularExpressionMatch& m) {
        QString t = m.captured(1);
        QStringList groups;
        if (t.startsWith(QLatin1Char('+'))) {
            groups << QStringLiteral("plus");
            t = t.mid(1);
        }
        QStringList raw = t.split(QRegularExpression(QStringLiteral("[\\s-]+")), Qt::SkipEmptyParts);
        if (raw.size() == 1 && raw[0].size() == 10) // 0771234567 -> 077 123 4567
            raw = {raw[0].left(3), raw[0].mid(3, 3), raw[0].mid(6)};
        for (const QString& g : raw)
            groups << digitsOneByOne(g);
        return groups.join(QStringLiteral(", "));
    });
    // Money: Rs. 1,500.50 / රු. 500 / LKR 500 / $ 20 / 500 rupees.
    static const QRegularExpression money(QStringLiteral(R"((Rs\.?|LKR|රු\.?|\$|USD)\s?(\d[\d,]*)(?:\.(\d{1,2}))?)"),
                                          QRegularExpression::CaseInsensitiveOption);
    replaceAll(money, [](const QRegularExpressionMatch& m) {
        const QString cur = m.captured(1).toLower();
        const bool dollar = cur == QLatin1String("$") || cur == QLatin1String("usd");
        QString out = (dollar ? QStringLiteral("ḍolar ") : QStringLiteral("rupiyal ")) + numberWord(m.captured(2));
        if (!m.captured(3).isEmpty() && m.captured(3).toInt() > 0)
            out += (dollar ? QStringLiteral(" śata ") : QStringLiteral(" śata ")) + sinhalaNumber(m.captured(3).leftJustified(2, QLatin1Char('0')).toInt());
        return out;
    });
    // Dates: 2024-05-12, 12/05/2024 (day/month/year), 12.05.2024.
    static const QRegularExpression isoDate(QStringLiteral(R"(\b(\d{4})-(\d{1,2})-(\d{1,2})\b)"));
    replaceAll(isoDate, [](const QRegularExpressionMatch& m) {
        const int mo = m.captured(2).toInt();
        if (monthName(mo).isEmpty())
            return m.captured(0);
        return sinhalaNumber(m.captured(1).toInt()) + QLatin1Char(' ') + monthName(mo) + QLatin1Char(' ') +
               sinhalaNumber(m.captured(3).toInt());
    });
    static const QRegularExpression dmyDate(QStringLiteral(R"(\b(\d{1,2})[/.](\d{1,2})[/.](\d{4})\b)"));
    replaceAll(dmyDate, [](const QRegularExpressionMatch& m) {
        const int mo = m.captured(2).toInt();
        if (monthName(mo).isEmpty())
            return m.captured(0);
        return sinhalaNumber(m.captured(3).toInt()) + QLatin1Char(' ') + monthName(mo) + QLatin1Char(' ') +
               sinhalaNumber(m.captured(1).toInt());
    });
    // Time: 10:30 -> "dahayayi tihayi" (10.30 is also common, but that is a decimal too: only ':' here).
    static const QRegularExpression clock(QStringLiteral(R"(\b(\d{1,2}):(\d{2})\b)"));
    replaceAll(clock, [](const QRegularExpressionMatch& m) {
        const int h = m.captured(1).toInt(), mi = m.captured(2).toInt();
        if (h > 24 || mi > 59)
            return m.captured(0);
        return sinhalaNumber(h) + QStringLiteral("yi") + (mi ? QLatin1Char(' ') + sinhalaNumber(mi) + QStringLiteral("yi") : QString());
    });
    // Percent: 25% -> "siyayaṭa visipaha".
    static const QRegularExpression percent(QStringLiteral(R"((\d[\d,]*)(?:\.(\d+))?\s?%)"));
    replaceAll(percent, [](const QRegularExpressionMatch& m) {
        QString n = numberWord(m.captured(1));
        if (!m.captured(2).isEmpty())
            n += QStringLiteral(" daśama ") + digitsOneByOne(m.captured(2));
        return QStringLiteral("siyayaṭa ") + n;
    });
    // Ordinals: 1st, 2nd, 3rd, 21st -> "<n> veni".
    static const QRegularExpression ordinal(QStringLiteral(R"(\b(\d+)(st|nd|rd|th)\b)"), QRegularExpression::CaseInsensitiveOption);
    replaceAll(ordinal, [](const QRegularExpressionMatch& m) { return numberWord(m.captured(1)) + QStringLiteral(" veni"); });
    // Decimals: 2.5 -> "deka daśama paha".
    static const QRegularExpression decimal(QStringLiteral(R"((\d[\d,]*)\.(\d+))"));
    replaceAll(decimal, [](const QRegularExpressionMatch& m) {
        return numberWord(m.captured(1)) + QStringLiteral(" daśama ") + digitsOneByOne(m.captured(2));
    });
    // Other numbers ("007" with leading zeros is read digit by digit).
    static const QRegularExpression number(QStringLiteral(R"(\d{1,3}(?:,\d{3})+|\d+)"));
    replaceAll(number, [](const QRegularExpressionMatch& m) {
        const QString d = m.captured(0);
        if (d.size() > 1 && d.startsWith(QLatin1Char('0')))
            return digitsOneByOne(d);
        if (QString(d).remove(QLatin1Char(',')).size() > 15)
            return digitsOneByOne(d);
        return numberWord(d);
    });
    // English words -> pronunciation in the voice's letters (outside the
    // parts converted above).
    static const QRegularExpression english(QStringLiteral(R"([A-Za-z][A-Za-z']*)"));
    QString out;
    qsizetype i = 0;
    while (i < s.size()) {
        const qsizetype open = s.indexOf(QChar(0xE000), i);
        const QString plain = s.mid(i, open < 0 ? -1 : open - i);
        qsizetype last = 0;
        auto it = english.globalMatch(plain);
        while (it.hasNext()) {
            const auto m = it.next();
            out += plain.mid(last, m.capturedStart() - last);
            const QString w = m.captured(0);
            out += en ? en->romanize(w) : (w.size() <= 5 && w == w.toUpper() ? spellLetters(w) : soundOut(w));
            last = m.capturedEnd();
        }
        out += plain.mid(last);
        if (open < 0)
            break;
        const qsizetype close = s.indexOf(QChar(0xE001), open);
        out += s.mid(open + 1, (close < 0 ? s.size() : close) - open - 1);
        i = close < 0 ? s.size() : close + 1;
    }
    out.remove(QChar(0xE000));
    out.remove(QChar(0xE001));
    return out;
}

} // namespace mf
