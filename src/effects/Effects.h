#pragma once
// Effect and transition library (CPU, multi-threaded).
//
// An effect instance on a clip is stored in clip.look["effects"] as
// {uid, type, enabled, settings{...}}. Its numeric parameters are ordinary
// animatable clip properties named "fx.<uid>.<param>", so they get
// keyframes, undo, saving and the curve editor automatically. Non-numeric
// settings (colours, LUT file) live in "settings".

#include <QImage>
#include <QJsonObject>
#include <QString>
#include <QVector>

#include <functional>

namespace mf {

struct ParamDef {
    QString key;
    QString label;
    double min = 0, max = 100, def = 0, step = 1;
    QString suffix;
    bool pixels = false; // a size in canvas pixels (scaled with the preview resolution)
};

struct SettingDef {
    enum class Kind { Colour, File, Choice };
    QString key;
    QString label;
    Kind kind = Kind::Colour;
    QString def;              // "#AARRGGBB", path, or choice index
    QStringList choices;
};

struct EffectDef {
    QString id;
    QString name;
    QString category;
    QString description;
    QVector<ParamDef> params;
    QVector<SettingDef> settings;
    bool heavy = false;       // noticeably slower; shown in the library
};

const QVector<EffectDef>& effectRegistry();
const EffectDef* findEffect(const QString& id);

struct EffectContext {
    double scale = 1.0;  // output pixels per canvas pixel
    double timeSec = 0;  // timeline time (animated noise etc.)
    qint64 frame = 0;
};

using ParamFn = std::function<double(const QString& key)>;

// Applies one effect in place. `img` is ARGB32 premultiplied at output size.
void applyEffect(const QString& type, QImage& img, const ParamFn& param, const QJsonObject& settings,
                 const EffectContext& ctx);

QString effectPropertyName(const QString& uid, const QString& key);

// ------------------------------------------------------------ transitions
struct TransitionDef {
    QString id;
    QString name;
    QString description;
    bool directional = false;
};
const QVector<TransitionDef>& transitionRegistry();
const TransitionDef* findTransition(const QString& id);

enum class Direction { Left = 0, Right, Up, Down };

// Mixes outgoing `a` (may be a transparent image) into incoming `b` for
// progress p in 0..1. Both images have the same size.
QImage applyTransition(const QString& type, const QImage& a, const QImage& b, double p, Direction dir,
                       const EffectContext& ctx);

// .cube 3D LUT loading (cached). Returns false if the file can't be read.
bool loadCubeLut(const QString& path, int* size, QVector<float>* data, QString* error = nullptr);

} // namespace mf
