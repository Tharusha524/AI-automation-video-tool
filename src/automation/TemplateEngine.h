#pragma once
// Template-driven automatic video generation.
//
// A template is a JSON document (built-in ones are compiled into the app;
// user templates go in <data>/Templates as *.mftemplate.json). It declares
// the inputs it needs ("slots": texts, colours, images, a list of photos /
// videos, music) and timed sections (intro, a body repeated for every media
// item, outro, plus whole-video overlays). Each section lists layers: text,
// shapes, solids, media, adjustment layers and cameras with keyframes,
// effects, transitions and motion presets.
//
// The generator turns a template + the user's inputs into ordinary timeline
// tracks. With music, section and scene boundaries and "beat:N" entrances are
// snapped to the detected beats. Nothing is hidden: the result is a normal,
// fully editable timeline, applied as one undoable step.
//
// See docs/templates.md for the format.

#include "BeatDetector.h"
#include "ClipAnalysis.h"
#include "SpeechCuts.h"
#include "Timeline.h"

#include <QHash>
#include <QSet>
#include <QImage>
#include <QJsonObject>
#include <QSize>
#include <QStringList>

#include <atomic>

namespace mf {

class Project;

struct TemplateSlot {
    enum class Type { Text, TextList, Colour, Image, Media, MediaList, Audio };
    QString id;
    Type type = Type::Text;
    QString label;
    QString hint;
    QString defaultValue;
    bool required = false;
    int minItems = 0;
};

struct TemplateDef {
    QString id;
    QString name;
    QString category;
    QString description;
    QSize canvas{1920, 1080};
    Rational fps{30, 1};
    QString grade;           // default colour look
    QVector<TemplateSlot> inputs;
    QJsonObject json;        // full document (sections, layers...)
    QString sourcePath;      // ":/templates/..." or a user file

    const TemplateSlot* slot(const QString& slotId) const;
    static TemplateDef fromJson(const QJsonObject& o, QString* error);
};

// Built-in + user templates (user templates with the same id override).
QVector<TemplateDef> loadTemplates(const QString& userDir, QStringList* errors = nullptr);

struct ColourLook {
    QString id;
    QString name;
};
const QVector<ColourLook>& colourLooks();

struct GeneratorInput {
    QHash<QString, QString> texts;        // Text and TextList (newline-separated) slots
    QHash<QString, quint32> colours;      // Colour slots (ARGB)
    QHash<QString, QString> media;        // Image / Media / Audio slots -> media id
    QHash<QString, QStringList> lists;    // MediaList slots -> media ids (in order)
    bool beatSync = true;
    double sceneSeconds = 0;              // 0 = template default
    QString look;                         // colour look id ("" = template default)
    // Best-moment analysis per media id (optional): videos then use their best
    // stretch for each scene instead of a fixed part.
    QHash<QString, ClipAnalysis> moments;
    // Scene length factor per media id in repeated sections (story importance;
    // 1 = the template's length). With music the scene keeps whole bars.
    QHash<QString, double> sceneWeights;
    // Speech (optional): word timings per media id (source time). Videos
    // with speech are never cut inside a word: their part moves to the
    // pauses and a scene may grow a little (to the next beat) so a sentence
    // can finish.
    QHash<QString, SpeechWords> speech;
    // Videos whose own sound is kept (linked audio clip under the picture).
    QSet<QString> keepSound;
};

struct GeneratorResult {
    bool ok = false;
    QString error;
    QStringList warnings;
    QVector<Track> tracks;
    Flicks duration = 0;
    int scenes = 0;
    double bpm = 0;
};

// Pure function: builds tracks from the template, inputs and project media.
// `beats` (may be null) is the analysis of the music slot's media.
GeneratorResult generateVideo(const TemplateDef& tpl, const GeneratorInput& input, const Project& project,
                              const BeatInfo* beats);

// Replaces the project's timeline with the result (one undo step).
bool applyGenerated(Project& project, const TemplateDef& tpl, const GeneratorResult& result);

// Generates the template with these inputs (using `project`'s media and
// canvas) and renders `frames` evenly spaced preview frames at `size`.
// Empty if the inputs are incomplete. Safe to call from a worker thread.
QVector<QImage> renderTemplatePreview(const TemplateDef& tpl, const GeneratorInput& input, const Project& project,
                                      QSize size, int frames, const std::atomic<bool>* cancel = nullptr);

} // namespace mf
