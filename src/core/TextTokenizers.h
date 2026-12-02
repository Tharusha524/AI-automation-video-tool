#pragma once
// Text front-ends of the optional AI models (pure Qt Core, no plugin needed):
//
//  - SentencePieceBpe: the M2M-100 translation tokenizer (SentencePiece BPE
//    with "nmt_nfkc" normalisation), read from tokenizer.tsv
//    ("piece<TAB>score<TAB>id" lines; first line "#special bos=0 pad=1 ...").
//  - VitsVoice: the Sinhala VITS voices' text front-end (voice.json):
//    Sinhala script -> romanised letters -> model ids (with blanks).
//
// Both are checked against the reference files that come with the models
// (tokenizer_test.tsv, tokens_test.tsv).

#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace mf {

class SentencePieceBpe {
public:
    bool load(const QString& tsvPath, QString* error = nullptr);
    bool isLoaded() const { return !m_pieces.isEmpty(); }

    // Text -> piece ids (no language token, no end-of-sentence).
    QVector<qint64> encode(const QString& text) const;
    // Piece ids -> text (special and language tokens are skipped).
    QString decode(const QVector<qint64>& ids) const;
    // "__si__" style language token id (-1 if the model doesn't know it).
    qint64 languageId(const QString& code) const;

    qint64 bos() const { return m_bos; }
    qint64 pad() const { return m_pad; }
    qint64 eos() const { return m_eos; }
    qint64 unk() const { return m_unk; }
    qint64 decoderStart() const { return m_start; }

    static QString normalize(const QString& text); // nmt_nfkc + whitespace

private:
    struct Piece {
        double score = 0;
        qint64 id = 0;
    };
    QHash<QString, Piece> m_pieces;      // mergeable pieces
    QHash<qint64, QString> m_byId;       // every token (for decoding)
    QHash<QString, qint64> m_languages;  // "si" -> id
    qint64 m_bos = 0, m_pad = 1, m_eos = 2, m_unk = 3, m_start = 2;
};

// CLIP's text tokenizer (byte-level BPE; vocab.json + merges.txt).
class ClipBpe {
public:
    bool load(const QString& vocabJson, const QString& mergesTxt, QString* error = nullptr);
    bool isLoaded() const { return !m_vocab.isEmpty(); }
    // <start> + tokens + <end>, at most 77 ids.
    QVector<qint64> encode(const QString& text) const;

private:
    QStringList bpe(const QString& word) const;
    QHash<QString, qint64> m_vocab;
    QHash<QString, int> m_ranks; // "a b" -> merge rank
    QString m_byteChar[256];     // byte -> printable character (GPT-2 style)
    qint64 m_start = 49406, m_end = 49407;
};

class VitsVoice {
public:
    bool load(const QString& voiceJsonPath, QString* error = nullptr);
    bool isLoaded() const { return !m_letters.isEmpty(); }

    QString name() const { return m_name; }
    QString language() const { return m_language; }
    int sampleRate() const { return m_sampleRate; }
    // Model scales: noise, length (1 = normal; >1 = slower), noise width.
    float noise() const { return m_noise; }
    float length() const { return m_length; }
    float noiseWidth() const { return m_noiseW; }

    QString romanize(const QString& text) const;
    // Model input ids for one sentence (romanised, unknown characters dropped,
    // blanks between letters when the voice uses them).
    QVector<qint64> ids(const QString& text) const;
    // Splits long text into sentences the model reads well.
    static QStringList sentences(const QString& text);
    // How many of the ids are letters (not blanks, spaces or punctuation).
    int letterCount(const QVector<qint64>& ids) const;

private:
    QString m_name, m_language;
    int m_sampleRate = 22050;
    bool m_addBlank = false;
    qint64 m_blank = 0;
    float m_noise = 0.667f, m_length = 1.0f, m_noiseW = 0.8f;
    QHash<QString, qint64> m_letters; // one character -> id
    QSet<qint64> m_letterIds;          // ids of real letters
    QStringList m_drop;
    QVector<QVector<std::pair<QString, QString>>> m_passes; // longest first
};

} // namespace mf
