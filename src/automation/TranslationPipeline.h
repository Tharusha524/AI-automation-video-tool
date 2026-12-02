#pragma once
// Better subtitle translation around the machine translation model:
//   - protected parts (names / brands from the glossary, URLs, e-mails,
//     @handles, #hashtags, numbers) are replaced by codes the model copies
//     (ZZ1, ZZ2...) and put back afterwards;
//   - the glossary forces a translation for a term ("offer" -> "දීමනාව") or
//     keeps it as it is;
//   - translation memory: lines translated before (and the user's own
//     corrections) are reused instead of asking the model again;
//   - subtitle lines that split one sentence are translated together and
//     split back over the lines;
//   - ? and ! at the end of a line are kept.

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace mf {

struct GlossaryTerm {
    QString source;      // as written in the source language (matched as a whole word, any case)
    QString target;      // translation to use; empty = keep the source term as it is
    QString from, to;    // languages ("" = any)
};

class Glossary {
public:
    QVector<GlossaryTerm> terms;
    bool load(const QString& path);
    bool save(const QString& path) const;
};

class TranslationMemory {
public:
    bool load(const QString& path);
    bool save(const QString& path) const;
    QString lookup(const QString& from, const QString& to, const QString& source) const;
    // fromUser: a correction typed by the user (wins over machine translations).
    void add(const QString& from, const QString& to, const QString& source, const QString& translation, bool fromUser);
    int size() const { return int(m_entries.size()); }

private:
    static QString key(const QString& from, const QString& to, const QString& source);
    struct Entry {
        QString translation;
        bool user = false;
    };
    QHash<QString, Entry> m_entries;
};

struct TranslatedLines {
    QStringList lines;
    int fromMemory = 0;   // lines reused from the memory
    int machine = 0;      // sentences sent to the model
};

// machine: translates a list of sentences (same order, same count).
// gapsAfter[i]: seconds between line i and line i+1 (lines further apart are
// never joined into one sentence); may be empty.
TranslatedLines translateLines(const QStringList& lines, const QVector<double>& gapsAfter, const QString& from,
                               const QString& to, const Glossary& glossary, TranslationMemory* memory,
                               const std::function<QStringList(const QStringList&)>& machine);

} // namespace mf
