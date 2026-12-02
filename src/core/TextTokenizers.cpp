#include "TextTokenizers.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextStream>

#include <algorithm>
#include <climits>
#include <queue>

namespace mf {

// ============================================================ SentencePiece
bool SentencePieceBpe::load(const QString& path, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Cannot open %1").arg(path);
        return false;
    }
    m_pieces.clear();
    m_byId.clear();
    m_languages.clear();
    static const QRegularExpression lang(QStringLiteral("^__([a-z]{2,3})__$"));
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).remove(QLatin1Char('\r')).remove(QLatin1Char('\n'));
        if (line.isEmpty())
            continue;
        const QStringList parts = line.split(QLatin1Char('\t'));
        if (line.startsWith(QLatin1String("#special"))) {
            for (const QString& kv : parts.mid(1)) {
                const QString k = kv.section(QLatin1Char('='), 0, 0);
                const qint64 v = kv.section(QLatin1Char('='), 1).toLongLong();
                if (k == QLatin1String("bos")) m_bos = v;
                else if (k == QLatin1String("pad")) m_pad = v;
                else if (k == QLatin1String("eos")) m_eos = v;
                else if (k == QLatin1String("unk")) m_unk = v;
                else if (k == QLatin1String("start")) m_start = v;
            }
            continue;
        }
        if (parts.size() < 3)
            continue;
        const QString& piece = parts[0];
        const qint64 id = parts[2].toLongLong();
        m_byId.insert(id, piece);
        const auto m = lang.match(piece);
        if (m.hasMatch()) {
            m_languages.insert(m.captured(1), id);
            continue;
        }
        if (piece == QLatin1String("<unk>") || piece == QLatin1String("<s>") || piece == QLatin1String("</s>") ||
            piece == QLatin1String("<pad>"))
            continue;
        m_pieces.insert(piece, {parts[1].toDouble(), id});
    }
    if (m_pieces.isEmpty()) {
        if (error) *error = QStringLiteral("%1 is not a tokenizer file").arg(path);
        return false;
    }
    return true;
}

QString SentencePieceBpe::normalize(const QString& text)
{
    // NFKC folds full-width letters, ligatures, circled digits...; control
    // characters go; any run of whitespace becomes one space.
    QString s = text.normalized(QString::NormalizationForm_KC);
    QString out;
    out.reserve(s.size());
    bool space = false;
    for (QChar c : s) {
        // Zero-width characters count as spaces (as in SentencePiece's nmt_nfkc).
        const char16_t u = c.unicode();
        if (c.isSpace() || (u >= 0x200B && u <= 0x200F) || u == 0xFEFF || u == 0x2028 || u == 0x2029) {
            space = true;
            continue;
        }
        if (c.category() == QChar::Other_Control)
            continue;
        if (space && !out.isEmpty())
            out += QLatin1Char(' ');
        space = false;
        out += c;
    }
    return out;
}

QVector<qint64> SentencePieceBpe::encode(const QString& text) const
{
    QVector<qint64> ids;
    const QString norm = normalize(text);
    if (norm.isEmpty())
        return ids;
    QString s = QChar(0x2581) + norm;
    s.replace(QLatin1Char(' '), QChar(0x2581));

    // Symbols = Unicode characters (surrogate pairs kept together), linked list.
    struct Sym {
        int prev, next;
        QString text;
        bool alive = true;
    };
    std::vector<Sym> sym;
    for (int i = 0; i < s.size();) {
        const int n = s[i].isHighSurrogate() && i + 1 < s.size() ? 2 : 1;
        sym.push_back({int(sym.size()) - 1, int(sym.size()) + 1, s.mid(i, n)});
        i += n;
    }
    sym.back().next = -1;
    // Agenda: best merge first (highest score), leftmost on ties.
    struct Cand {
        double score;
        int left, right;
        QString merged;
    };
    auto worse = [](const Cand& a, const Cand& b) { return a.score < b.score || (a.score == b.score && a.left > b.left); };
    std::priority_queue<Cand, std::vector<Cand>, decltype(worse)> agenda(worse);
    auto tryPair = [&](int l, int r) {
        if (l < 0 || r < 0)
            return;
        const QString m = sym[size_t(l)].text + sym[size_t(r)].text;
        const auto it = m_pieces.constFind(m);
        if (it != m_pieces.constEnd())
            agenda.push({it->score, l, r, m});
    };
    for (size_t i = 0; i + 1 < sym.size(); ++i)
        tryPair(int(i), int(i + 1));
    while (!agenda.empty()) {
        const Cand c = agenda.top();
        agenda.pop();
        Sym& L = sym[size_t(c.left)];
        Sym& R = sym[size_t(c.right)];
        // Stale entry (one side already merged into something else).
        if (!L.alive || !R.alive || L.next != c.right || L.text + R.text != c.merged)
            continue;
        L.text = c.merged;
        L.next = R.next;
        R.alive = false;
        if (R.next >= 0)
            sym[size_t(R.next)].prev = c.left;
        tryPair(L.prev, c.left);
        tryPair(c.left, L.next);
    }
    // Pieces -> ids; a run of unknown characters is one <unk>.
    bool prevUnk = false;
    for (int i = 0; i >= 0 && i < int(sym.size()); i = sym[size_t(i)].next) {
        const auto it = m_pieces.constFind(sym[size_t(i)].text);
        if (it == m_pieces.constEnd()) {
            if (!prevUnk)
                ids.push_back(m_unk);
            prevUnk = true;
        } else {
            ids.push_back(it->id);
            prevUnk = false;
        }
    }
    return ids;
}

QString SentencePieceBpe::decode(const QVector<qint64>& ids) const
{
    QString s;
    for (qint64 id : ids) {
        if (id == m_bos || id == m_eos || id == m_pad || id == m_unk)
            continue;
        const QString p = m_byId.value(id);
        if (p.startsWith(QLatin1String("__")) && p.endsWith(QLatin1String("__")))
            continue; // language token
        s += p;
    }
    s.replace(QChar(0x2581), QLatin1Char(' '));
    // The model never sees the zero-width joiner (it becomes a space), so it
    // writes "sh+virama SPACE r+ii": put the joiner back for this very common word (Sri).
    s.replace(QStringLiteral(u"ශ් රී"), QStringLiteral(u"ශ්‍රී"));
    return s.trimmed();
}

qint64 SentencePieceBpe::languageId(const QString& code) const { return m_languages.value(code.toLower(), -1); }

// ================================================================ CLIP BPE
bool ClipBpe::load(const QString& vocabJson, const QString& mergesTxt, QString* error)
{
    QFile v(vocabJson), m(mergesTxt);
    if (!v.open(QIODevice::ReadOnly) || !m.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Cannot open the CLIP tokenizer files.");
        return false;
    }
    m_vocab.clear();
    m_ranks.clear();
    const QJsonObject o = QJsonDocument::fromJson(v.readAll()).object();
    for (auto it = o.begin(); it != o.end(); ++it)
        m_vocab.insert(it.key(), it.value().toInteger());
    int rank = 0;
    const QList<QByteArray> lines = m.readAll().split('\n');
    for (int i = 1; i < lines.size(); ++i) { // line 0 is "#version"
        const QString l = QString::fromUtf8(lines[i]).trimmed();
        if (!l.isEmpty())
            m_ranks.insert(l, rank++);
    }
    // Bytes -> characters: printable bytes map to themselves, the rest to 256+n.
    int n = 0;
    for (int b = 0; b < 256; ++b) {
        const bool keep = (b >= '!' && b <= '~') || (b >= 0xA1 && b <= 0xAC) || (b >= 0xAE && b <= 0xFF);
        m_byteChar[b] = QString(QChar(keep ? b : 256 + n++));
    }
    m_start = m_vocab.value(QStringLiteral("<|startoftext|>"), 49406);
    m_end = m_vocab.value(QStringLiteral("<|endoftext|>"), 49407);
    if (m_vocab.isEmpty() || m_ranks.isEmpty()) {
        if (error) *error = QStringLiteral("The CLIP tokenizer files are empty.");
        return false;
    }
    return true;
}

QStringList ClipBpe::bpe(const QString& token) const
{
    QStringList word;
    for (int i = 0; i < token.size(); ++i)
        word << token.mid(i, 1);
    word.last() += QStringLiteral("</w>");
    while (word.size() > 1) {
        int best = -1, bestRank = INT_MAX;
        for (int i = 0; i + 1 < word.size(); ++i) {
            const auto it = m_ranks.constFind(word[i] + QLatin1Char(' ') + word[i + 1]);
            if (it != m_ranks.constEnd() && *it < bestRank) {
                bestRank = *it;
                best = i;
            }
        }
        if (best < 0)
            break;
        // Merge every occurrence of this pair (left to right), like the original.
        const QString a = word[best], b = word[best + 1];
        QStringList merged;
        for (int i = 0; i < word.size();) {
            if (i + 1 < word.size() && word[i] == a && word[i + 1] == b) {
                merged << a + b;
                i += 2;
            } else {
                merged << word[i++];
            }
        }
        word = merged;
    }
    return word;
}

QVector<qint64> ClipBpe::encode(const QString& text) const
{
    QVector<qint64> ids{m_start};
    QString t = text.simplified().toLower();
    static const QRegularExpression pat(
        QString::fromUtf8(R"(<\|startoftext\|>|<\|endoftext\|>|'s|'t|'re|'ve|'m|'ll|'d|[\p{L}]+|[\p{N}]|[^\s\p{L}\p{N}]+)"),
        QRegularExpression::CaseInsensitiveOption);
    auto it = pat.globalMatch(t);
    while (it.hasNext() && ids.size() < 76) {
        const QByteArray utf8 = it.next().captured(0).toUtf8();
        QString chars;
        for (char c : utf8)
            chars += m_byteChar[uchar(c)];
        for (const QString& piece : bpe(chars)) {
            if (ids.size() >= 76)
                break;
            ids.push_back(m_vocab.value(piece, m_end));
        }
    }
    ids.push_back(m_end);
    return ids;
}

// ================================================================ VITS voice
bool VitsVoice::load(const QString& path, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("Cannot open %1").arg(path);
        return false;
    }
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    m_name = o.value("name").toString();
    m_language = o.value("language").toString();
    m_sampleRate = o.value("sample_rate").toInt(22050);
    m_addBlank = o.value("add_blank").toBool();
    m_blank = o.value("blank").toInteger();
    m_noise = float(o.value("noise").toDouble(0.667));
    m_length = float(o.value("length").toDouble(1.0));
    m_noiseW = float(o.value("noise_dp").toDouble(0.8));
    m_letters.clear();
    const QJsonObject letters = o.value("letters").toObject();
    m_letterIds.clear();
    for (auto it = letters.begin(); it != letters.end(); ++it) {
        m_letters.insert(it.key(), it.value().toInteger());
        if (!it.key().isEmpty() && it.key()[0].isLetter())
            m_letterIds.insert(it.value().toInteger());
    }
    m_drop.clear();
    for (const QJsonValue& v : o.value("drop").toArray())
        m_drop << v.toString();
    m_passes.clear();
    for (const QJsonValue& pass : o.value("romanize").toArray()) {
        QVector<std::pair<QString, QString>> rules;
        for (const QJsonValue& r : pass.toArray()) {
            const QJsonArray a = r.toArray();
            if (a.size() == 2 && !a[0].toString().isEmpty())
                rules.push_back({a[0].toString(), a[1].toString()});
        }
        // Longest patterns first (stable: equal lengths keep the file order).
        std::stable_sort(rules.begin(), rules.end(),
                         [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
        m_passes.push_back(rules);
    }
    if (m_letters.isEmpty() || m_passes.isEmpty()) {
        if (error) *error = QStringLiteral("%1 is not a voice description").arg(path);
        return false;
    }
    return true;
}

QString VitsVoice::romanize(const QString& text) const
{
    QString s = text;
    for (const QString& d : m_drop)
        s.remove(d);
    for (const auto& pass : m_passes)
        for (const auto& [from, to] : pass)
            s.replace(from, to);
    return s;
}

QVector<qint64> VitsVoice::ids(const QString& text) const
{
    QString r = romanize(text).toLower();
    r.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    r = r.trimmed();
    QVector<qint64> out;
    if (m_addBlank)
        out.push_back(m_blank);
    for (int i = 0; i < r.size(); ++i) {
        const int n = r[i].isHighSurrogate() && i + 1 < r.size() ? 2 : 1;
        const auto it = m_letters.constFind(r.mid(i, n));
        i += n - 1;
        if (it == m_letters.constEnd())
            continue; // not something the voice can say (digits, other scripts...)
        out.push_back(*it);
        if (m_addBlank)
            out.push_back(m_blank);
    }
    return out;
}

int VitsVoice::letterCount(const QVector<qint64>& ids) const
{
    int n = 0;
    for (qint64 id : ids)
        n += m_letterIds.contains(id);
    return n;
}

QStringList VitsVoice::sentences(const QString& text)
{
    QStringList out;
    // Split after . ! ? and the Sinhala full stop (and at line breaks), keeping
    // the punctuation (it shapes the intonation). Not inside numbers (2.5,
    // 10.30) or after abbreviations (Rs. 500, Dr. Silva).
    static const QStringList abbrev = {QStringLiteral("rs"), QStringLiteral("mr"), QStringLiteral("mrs"),
                                       QStringLiteral("dr"), QStringLiteral("st"), QStringLiteral("no"),
                                       QStringLiteral("prof"), QStringLiteral(u"රු")};
    auto isStop = [](QChar c) { return c == QLatin1Char('.') || c == QLatin1Char('!') || c == QLatin1Char('?') || c == QChar(0x0DF4); };
    QStringList pieces;
    QString cur;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (c == QLatin1Char('\n')) {
            pieces << cur;
            cur.clear();
            continue;
        }
        cur += c;
        if (!isStop(c))
            continue;
        const QChar next = i + 1 < text.size() ? text[i + 1] : QChar(' ');
        if (isStop(next))
            continue; // "!!" / "...": end after the last one
        if (c == QLatin1Char('.') && i > 0 && text[i - 1].isDigit() && next.isDigit())
            continue; // 2.5
        if (!next.isSpace())
            continue;
        if (c == QLatin1Char('.')) {
            qsizetype w = cur.size() - 1;
            while (w > 0 && !cur[w - 1].isSpace() && !cur[w - 1].isPunct())
                --w;
            if (abbrev.contains(cur.mid(w, cur.size() - 1 - w).toLower()))
                continue; // Rs. 500
        }
        pieces << cur;
        cur.clear();
    }
    pieces << cur;
    for (const QString& piece : pieces) {
        const QString s = piece.trimmed();
        if (s.isEmpty())
            continue;
        // Very long sentences are split at commas so each piece stays natural.
        if (s.size() > 220) {
            QString cur;
            for (const QString& part : s.split(QLatin1Char(','))) {
                if (!cur.isEmpty() && cur.size() + part.size() > 200) {
                    out << cur.trimmed() + QLatin1Char(',');
                    cur.clear();
                }
                cur += (cur.isEmpty() ? QString() : QStringLiteral(",")) + part;
            }
            if (!cur.trimmed().isEmpty())
                out << cur.trimmed();
        } else {
            out << s;
        }
    }
    return out;
}

} // namespace mf
