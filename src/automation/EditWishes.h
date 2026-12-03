#pragma once
// "Tell me what to change": typed wishes ("make it 30 seconds and the
// captions yellow", "remove sentence 3", "start with the part about the gym")
// turned into edits. Offline and instant: a small built-in understanding of
// editing words (English), no AI model. Pure functions.

#include <QString>
#include <QVector>

namespace mf {

struct EditWish {
    enum class Kind {
        Undo,
        Shorter, Longer, LengthSeconds, FullLength,
        CaptionsBigger, CaptionsSmaller, CaptionsHigher, CaptionsLower, CaptionsOn, CaptionsOff, CaptionColour,
        MusicQuieter, MusicLouder, MusicOff, MusicChange,
        OtherStyle, Style, Format,
        DropPart, StartWith,
        Title, NoTitle,
        NotYet,   // understood, but not something Auto Edit can do yet
        Unknown,
    };
    Kind kind = Kind::Unknown;
    double seconds = 0;   // LengthSeconds
    double amount = 1;    // Bigger/Smaller/Higher/Lower...: how many steps ("much bigger" = 2)
    QString style;        // Style: "talk", "event-slideshow", "product-ad", "social-ad"
    int format = 0;       // Format: 1 landscape, 2 vertical
    quint32 colour = 0;   // CaptionColour (ARGB)
    int sentence = 0;     // DropPart / StartWith by number ("sentence 3"), 1-based
    QString text;         // DropPart / StartWith by words, Title text, or what was not understood
    QString understood;   // in plain words, for the answer ("Make it 30 s long")
};

// One wish per clause ("..., and ...", "...; ..."). Text in quotes is kept as typed.
QVector<EditWish> understandWishes(const QString& prompt);

// Examples for the hint and for "I didn't understand".
QStringList wishExamples();

} // namespace mf
