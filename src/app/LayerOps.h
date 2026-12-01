#pragma once
// Undoable edits of a layer's look: effects, masks, transitions.
// (Kept in the app module because they need the effects registry.)

#include "LayerContent.h"

#include <QJsonValue>
#include <QSizeF>

namespace mf {

class Project;

namespace layer_ops {

// Adds an effect with its default parameters; returns its uid.
QString addEffect(Project& project, const QString& clipId, const QString& type);
bool removeEffect(Project& project, const QString& clipId, const QString& uid);
bool moveEffect(Project& project, const QString& clipId, const QString& uid, int delta);
bool setEffectEnabled(Project& project, const QString& clipId, const QString& uid, bool enabled);
bool setEffectSetting(Project& project, const QString& clipId, const QString& uid, const QString& key,
                      const QJsonValue& value);

// Adds a mask covering `size` (content pixels) at the content centre.
QString addMask(Project& project, const QString& clipId, MaskRef::Shape shape, QSizeF size);
bool removeMask(Project& project, const QString& clipId, const QString& uid);
bool setMaskOptions(Project& project, const QString& clipId, const QString& uid, MaskRef::Mode mode, bool invert);

bool setTransition(Project& project, const QString& clipId, bool in, const TransitionRef& t);
bool setBlend(Project& project, const QString& clipId, BlendMode m);
bool setMatte(Project& project, const QString& clipId, MatteMode m);
bool setMotionBlur(Project& project, const QString& clipId, bool on);
bool set3D(Project& project, const QString& clipId, bool on);

} // namespace layer_ops
} // namespace mf
