#include "TranslationPipeline.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>

namespace mf {

// --------------------------------------------------------------- files
bool Glossary::load(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    terms.clear();
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).object().value("terms").toArray()) {
        const QJsonObject o = v.toObject();
        GlossaryTerm t{o.value("source").toString().trimmed(), o.value("target").toString().trimmed(),
                       o.value("from").toString(), o.value("to").toString()};
        if (!t.source.isEmpty())
            terms << t;
    }
    return true;
}

bool Glossary::save(const QString& path) const
{
    QJsonArray a;
    for (const GlossaryTerm& t : terms)
        a.append(QJsonObject{{"source", t.source}, {"target", t.target}, {"from", t.from}, {"to", t.to}});
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(QJsonObject{{"version", 1}, {"terms", a}}).toJson());
    return f.commit();
}

QString TranslationMemory::key(const QString& from, const QString& to, const QString& source)
{
    return from + QLatin1Char('|') + to + QLatin1Char('|') + source.simplified().toLower();
}

bool TranslationMemory::load(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    m_entries.clear();
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object().value("entries").toObject();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonObject e = it.value().toObject();
        m_entries.insert(it.key(), {e.value("t").toString(), e.value("user").toBool()});
    }
    return true;
}

bool TranslationMemory::save(const QString& path) const
{
    QJsonObject o;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it)
        o.insert(it.key(), QJsonObject{{"t", it->translation}, {"user", it->user}});
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(QJsonObject{{"version", 1}, {"entries", o}}).toJson(QJsonDocument::Compact));
    return f.commit();
}

QString TranslationMemory::lookup(const QString& from, const QString& to, const QString& source) const
{
    return m_entries.value(key(from, to, source)).translation;
}

void TranslationMemory::add(const QString& from, const QString& to, const QString& source, const QString& translation,
                            bool fromUser)
{
    if (source.trimmed().isEmpty() || translation.trimmed().isEmpty())
        return;
    const QString k = key(from, to, source);
    const auto it = m_entries.constFind(k);
    if (it != m_entries.constEnd() && it->user && !fromUser)
        return; // the user's correction stays
    m_entries.insert(k, {translation.trimmed(), fromUser});
}

// --------------------------------------------------------------- pipeline
namespace {

bool endsSentence(const QString& s)
{
    const QString t = s.trimmed();
    if (t.isEmpty())
        return true;
    static const QString stops = QStringLiteral(".!?…෴。\"'”)");
    return stops.contains(t.back());
}

struct Protected {
    QString text;
    QStringList restore; // ZZ<n+1> -> restore[n]
};

Protected protect(const QString& text, const QString& from, const QString& to, const Glossary& glossary)
{
    Protected p;
    p.text = text;
    auto replaceRe = [&](const QRegularExpression& re, const std::function<QString(const QRegularExpressionMatch&)>& value) {
        QString out;
        qsizetype last = 0;
        auto it = re.globalMatch(p.text);
        while (it.hasNext()) {
            const auto m = it.next();
            out += p.text.mid(last, m.capturedStart() - last);
            p.restore << value(m);
            out += QStringLiteral("ZZ%1").arg(p.restore.size());
            last = m.capturedEnd();
        }
        out += p.text.mid(last);
        p.text = out;
    };
    // Glossary terms first (longest first: "Motion Forge Studio" before "Studio").
    QVector<GlossaryTerm> terms;
    for (const GlossaryTerm& t : glossary.terms)
        if ((t.from.isEmpty() || t.from == from) && (t.to.isEmpty() || t.to == to))
            terms << t;
    std::stable_sort(terms.begin(), terms.end(), [](const GlossaryTerm& a, const GlossaryTerm& b) { return a.source.size() > b.source.size(); });
    for (const GlossaryTerm& t : terms) {
        const QRegularExpression re(QStringLiteral("(?<![\\w])") + QRegularExpression::escape(t.source) + QStringLiteral("(?![\\w])"),
                                    QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
        replaceRe(re, [&](const QRegularExpressionMatch& m) { return t.target.isEmpty() ? m.captured(0) : t.target; });
    }
    // URLs, e-mails, @handles, #hashtags, numbers (with their separators).
    // (Numbers stuck to letters, like the codes' own "ZZ1" or "MP4", are left alone.)
    static const QRegularExpression keep(QStringLiteral(
        R"((https?://\S+|www\.\S+|[\w.+-]+@[\w-]+\.[\w.]+|[@#][\w_]+|\b[\w-]+\.(?:com|lk|org|net|io)\b|(?<![A-Za-z0-9])\d[\d,.:/-]*\d|(?<![A-Za-z0-9])\d(?![A-Za-z0-9])))"));
    replaceRe(keep, [](const QRegularExpressionMatch& m) { return m.captured(0); });
    return p;
}

// How many of the codes ZZ1..ZZn are still in the model's output.
int codesFound(const QString& text, int n)
{
    int found = 0;
    for (int i = 1; i <= n; ++i)
        found += text.contains(QRegularExpression(QStringLiteral("Z\\s?Z\\s?%1(?!\\d)").arg(i), QRegularExpression::CaseInsensitiveOption));
    return found;
}

QString restore(QString text, const QStringList& values)
{
    // From the highest number down (ZZ12 before ZZ1); the model sometimes adds
    // a space inside ("ZZ 1") or changes the case.
    for (int i = values.size(); i >= 1; --i) {
        const QRegularExpression re(QStringLiteral("Z\\s?Z\\s?%1(?!\\d)").arg(i), QRegularExpression::CaseInsensitiveOption);
        text.replace(re, values[i - 1]);
    }
    return text;
}

// The ending ? / ! of the source is kept (the model sometimes drops it).
QString keepEnding(const QString& source, QString out)
{
    const QString s = source.trimmed();
    out = out.trimmed();
    if (s.isEmpty() || out.isEmpty())
        return out;
    const QChar end = s.back();
    if ((end == QLatin1Char('?') || end == QLatin1Char('!')) && !out.endsWith(end)) {
        while (!out.isEmpty() && (out.back() == QLatin1Char('.') || out.back() == QChar(0x0DF4)))
            out.chop(1);
        out += end;
    }
    return out;
}

// Splits a translated sentence over n lines in proportion to the source lines.
QStringList splitOver(const QString& text, const QVector<int>& sourceLengths)
{
    const int n = int(sourceLengths.size());
    if (n <= 1)
        return {text};
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int total = 0;
    for (int l : sourceLengths)
        total += std::max(1, l);
    QStringList out;
    const int nw = int(words.size());
    int w = 0, acc = 0;
    for (int i = 0; i < n; ++i) {
        acc += std::max(1, sourceLengths[i]);
        int until = i == n - 1 ? nw : int(std::lround(double(nw) * acc / total));
        until = std::min(until, nw - (n - 1 - i)); // leave a word for each line still to come
        until = std::clamp(std::max(until, w + 1), w, nw);
        out << words.mid(w, until - w).join(QLatin1Char(' '));
        w = until;
    }
    return out;
}

} // namespace

TranslatedLines translateLines(const QStringList& lines, const QVector<double>& gapsAfter, const QString& from,
                               const QString& to, const Glossary& glossary, TranslationMemory* memory,
                               const std::function<QStringList(const QStringList&)>& machine)
{
    TranslatedLines r;
    r.lines = QVector<QString>(lines.size()).toList();
    // 1. Group lines into sentences (a line without an ending, followed
    //    closely by the next one, continues the sentence; at most 3 lines).
    QVector<QVector<int>> groups;
    for (int i = 0; i < lines.size(); ++i) {
        if (lines[i].trimmed().isEmpty())
            continue;
        const bool join = !groups.isEmpty() && groups.last().last() == i - 1 && !endsSentence(lines[i - 1]) &&
                          groups.last().size() < 3 && (gapsAfter.isEmpty() || gapsAfter.value(i - 1, 0.0) < 0.6);
        if (join)
            groups.last() << i;
        else
            groups << QVector<int>{i};
    }
    // 2. Memory (whole lines the user or the model translated before).
    QVector<QVector<int>> todo;
    for (const QVector<int>& g : groups) {
        bool all = true;
        QStringList known;
        for (int i : g) {
            const QString t = memory ? memory->lookup(from, to, lines[i]) : QString();
            all = all && !t.isEmpty();
            known << t;
        }
        if (all) {
            for (int k = 0; k < g.size(); ++k)
                r.lines[g[k]] = known[k];
            r.fromMemory += int(g.size());
        } else {
            todo << g;
        }
    }
    // 3. The model, with protected parts.
    QStringList sentences;
    QVector<Protected> prot;
    for (const QVector<int>& g : todo) {
        QStringList parts;
        for (int i : g)
            parts << lines[i].trimmed();
        Protected p = protect(parts.join(QLatin1Char(' ')), from, to, glossary);
        sentences << p.text;
        prot << p;
    }
    QStringList out = sentences.isEmpty() ? QStringList() : machine(sentences);
    r.machine = int(sentences.size());
    // Safety net: a sentence whose codes the model changed is translated
    // again without codes (nothing may get lost).
    QVector<int> retry;
    QStringList rawSentences;
    for (int s = 0; s < todo.size() && s < out.size(); ++s)
        if (!prot[s].restore.isEmpty() && codesFound(out[s], int(prot[s].restore.size())) < prot[s].restore.size()) {
            retry << s;
            QStringList parts;
            for (int i : todo[s])
                parts << lines[i].trimmed();
            rawSentences << parts.join(QLatin1Char(' '));
        }
    if (!retry.isEmpty()) {
        const QStringList again = machine(rawSentences);
        for (int k = 0; k < retry.size(); ++k) {
            out[retry[k]] = again.value(k);
            prot[retry[k]].restore.clear();
        }
        r.machine += int(retry.size());
    }
    for (int s = 0; s < todo.size(); ++s) {
        const QVector<int>& g = todo[s];
        QString t = restore(out.value(s), prot[s].restore);
        QVector<int> lens;
        for (int i : g)
            lens << int(lines[i].trimmed().size());
        const QStringList pieces = splitOver(t, lens);
        for (int k = 0; k < g.size(); ++k) {
            const QString piece = keepEnding(lines[g[k]], pieces.value(k));
            r.lines[g[k]] = piece;
            if (memory && g.size() == 1)
                memory->add(from, to, lines[g[k]], piece, false);
        }
    }
    return r;
}

} // namespace mf
