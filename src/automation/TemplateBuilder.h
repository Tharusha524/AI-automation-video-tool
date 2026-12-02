#pragma once
// "Save Timeline as Template": turns the current timeline into a reusable
// template. Every layer is kept exactly (keyframes, effects, masks,
// transitions, motion paths...); the parts the user marks as editable become
// inputs ("slots") that the Template Wizard asks for next time:
//   - texts of text layers
//   - pictures / videos (always inputs: a template doesn't carry files)
//   - colours used by text, shapes and solids
//   - the music
// Saved as <data>/Templates/<id>.mftemplate.json.

#include "TemplateEngine.h"

namespace mf {

struct TemplateInputChoice {
    enum class Kind { Text, Picture, Video, Colour, Music };
    Kind kind = Kind::Text;
    QString key;          // what it replaces: text clip id / media id / colour "#aarrggbb"
    QString label;        // asked in the wizard
    QString current;      // current text / colour / file name
    bool editable = true; // false = kept as it is (pictures, videos and music are always inputs)
    int uses = 0;         // layers using it
};

struct TemplateBuildSpec {
    QString name;
    QString category = QStringLiteral("My Templates");
    QString description;
    QVector<TemplateInputChoice> inputs;
};

// What in the project's timeline can become an input (in timeline order).
QVector<TemplateInputChoice> findTemplateInputs(const Project& project);

// Builds the template document. Empty object (and `error`) if the timeline is empty.
QJsonObject buildTemplate(const Project& project, const TemplateBuildSpec& spec, QStringList* warnings,
                          QString* error);

// Writes the template into `dir` (created if needed); returns the file path.
QString saveUserTemplate(const QJsonObject& tpl, const QString& dir, QString* error);

// File-name safe id from a name ("My Promo!" -> "user-my-promo").
QString templateIdFor(const QString& name);

} // namespace mf
