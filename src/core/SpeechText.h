#pragma once
// Text normalisation for the Sinhala voice-over.
//
// The Sinhala voices read Sinhala script (and romanised letters). This step
// turns everything else into words they can say:
//   - numbers -> Sinhala number words (2024 -> "dedahas visihatara"),
//     decimals, percentages, money (Rs. / රු. / $), dates, times, ordinals;
//   - phone numbers -> digit by digit, in groups;
//   - English words -> their pronunciation (CMU Pronouncing Dictionary)
//     written in the voice's letters, so the same voice says them
//     ("today" -> "ṭaḍē"), the way English words are said in Sinhala speech.
// The output is romanised (the voice's letters); Sinhala script is left as it is.

#include <QHash>
#include <QString>
#include <QStringList>

namespace mf {

class EnglishPronouncer {
public:
    // cmudict.dict ("word PH ON EMES" lines). Returns false if unreadable.
    bool load(const QString& path, QString* error = nullptr);
    bool isLoaded() const { return !m_dict.isEmpty(); }
    int size() const { return int(m_dict.size()); }
    // Pronunciation in the voice's letters; spelled from the letters when the
    // word isn't in the dictionary (acronyms letter by letter).
    QString romanize(const QString& word) const;

private:
    QHash<QString, QString> m_dict; // lower-case word -> romanised pronunciation
};

// Sinhala number words (romanised). Works up to the billions.
QString sinhalaNumber(qint64 n);

// The whole normalisation (en may be null: English words are then spelled).
QString normalizeForSinhalaVoice(const QString& text, const EnglishPronouncer* en);

} // namespace mf
