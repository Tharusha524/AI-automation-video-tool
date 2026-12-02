// ClipInspector sections for Phase 5: time (speed/reverse), compositing,
// transitions, masks, effects and the camera.

#include "ClipInspector.h"

#include "SpeedRamp.h"

#include "Effects.h"
#include "LayerOps.h"
#include "Layers.h"
#include "Project.h"
#include "TimelineCommands.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

namespace mf {

namespace {
QGroupBox* section(const QString& title, QWidget* parent) { return new QGroupBox(title, parent); }
QFormLayout* form(QGroupBox* g)
{
    auto* f = new QFormLayout(g);
    f->setLabelAlignment(Qt::AlignRight);
    f->setHorizontalSpacing(8);
    f->setVerticalSpacing(4);
    return f;
}
QLabel* note(const QString& text, QWidget* parent)
{
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    return l;
}
QToolButton* smallButton(const QString& text, const QString& tip, QWidget* parent)
{
    auto* b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setFixedSize(24, 22);
    return b;
}
} // namespace

QString ClipInspector::structureSignature(const Clip& c)
{
    const LayerLook l = LayerLook::fromJson(c.look);
    QString sig = QString::number(int(c.kind)) + (l.is3D ? QStringLiteral("|3d") : QString());
    for (const EffectRef& e : l.effects)
        sig += QLatin1Char('|') + e.uid;
    for (const MaskRef& m : l.masks)
        sig += QStringLiteral("|m") + m.uid;
    return sig;
}

void ClipInspector::buildTimeSection()
{
    auto* g = section(tr("Time"), m_body);
    auto* f = form(g);
    auto* speed = new QDoubleSpinBox(g);
    speed->setRange(10, 1000);
    speed->setSuffix(tr(" %"));
    speed->setDecimals(0);
    speed->setSingleStep(5);
    speed->setKeyboardTracking(false);
    auto* reverse = new QCheckBox(tr("Play backwards"), g);
    auto* keepPitch = new QCheckBox(tr("Keep the pitch of the sound"), g);
    keepPitch->setToolTip(tr("On: voices sound normal at any speed. Off: the pitch follows the speed, like tape."));
    f->addRow(tr("Speed"), speed);
    f->addRow(tr("Reverse"), reverse);
    f->addRow(tr("Audio"), keepPitch);
    f->addRow(note(tr("Speed keeps the same content and changes the clip length."), g));
    // Speed ramp: smooth slow motion / speed-up inside the clip.
    auto* ramp = new QComboBox(g);
    for (const SpeedRampPreset& p : speedRampPresets()) {
        ramp->addItem(p.name, p.id);
        ramp->setItemData(ramp->count() - 1, p.description, Qt::ToolTipRole);
    }
    ramp->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    ramp->setMinimumContentsLength(8);
    auto* slow = new QSpinBox(g);
    slow->setRange(5, 100);
    slow->setValue(30);
    slow->setSuffix(tr(" % slowest"));
    auto* fast = new QSpinBox(g);
    fast->setRange(100, 1000);
    fast->setValue(250);
    fast->setSuffix(tr(" % fastest"));
    auto* applyRamp = new QToolButton(g);
    applyRamp->setText(tr("Apply"));
    auto* rampRow = new QHBoxLayout;
    rampRow->addWidget(ramp, 1);
    rampRow->addWidget(applyRamp);
    auto* rampSpeeds = new QHBoxLayout;
    rampSpeeds->addWidget(slow);
    rampSpeeds->addWidget(fast);
    f->addRow(tr("Speed ramp"), rampRow);
    f->addRow(QString(), rampSpeeds);
    auto* rampNote = note(QString(), g);
    f->addRow(rampNote);
    m_layout->addWidget(g);
    connect(applyRamp, &QToolButton::clicked, this, [this, ramp, slow, fast] {
        const Clip* c = clip();
        if (!m_project || !c)
            return;
        const MediaItem* m = m_project->findMedia(c->mediaId);
        const Flicks mediaLen = m && m->type != MediaType::Image && m->type != MediaType::Vector ? m->info.duration : 0;
        const QString id = ramp->currentData().toString();
        const double s = slow->value() / 100.0, fs = fast->value() / 100.0;
        // The clip and its linked audio / video get the same ramp (stay in sync).
        timeline_ops::updateClips(*m_project, m_project->timeline()->withLinked({m_clipId}),
                                  [&](Clip& cl) { applySpeedRamp(cl, id, s, fs, mediaLen); },
                                  tr("Speed Ramp \"%1\"").arg(ramp->currentText()));
    });
    connect(speed, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        if (!m_refreshing && m_project)
            timeline_ops::setSpeed(*m_project, m_clipId, v / 100.0);
    });
    connect(reverse, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_refreshing && m_project)
            timeline_ops::setReversed(*m_project, m_clipId, on);
    });
    connect(keepPitch, &QCheckBox::toggled, this, [this](bool on) {
        if (m_refreshing || !m_project)
            return;
        // The clip and its linked sound.
        timeline_ops::updateClips(*m_project, m_project->timeline()->withLinked({m_clipId}), [on](Clip& cl) {
            if (on) {
                cl.props.remove(prop::KeepPitch); // the default
            } else {
                Property p;
                p.value = 0;
                cl.props[prop::KeepPitch] = p;
            }
        }, on ? tr("Keep Pitch") : tr("Pitch Follows Speed"));
    });
    m_refreshers.push_back([this, speed, reverse, rampNote, keepPitch] {
        const Clip* c = clip();
        if (!c)
            return;
        const QSignalBlocker b1(speed), b2(reverse), b3(keepPitch);
        speed->setValue(c->speed * 100.0);
        reverse->setChecked(c->reversed);
        keepPitch->setChecked(c->value(prop::KeepPitch, m_time) >= 0.5);
        keepPitch->setEnabled(!c->reversed);
        const bool ramped = c->hasSpeedRamp();
        speed->setEnabled(!ramped);
        reverse->setEnabled(!ramped);
        rampNote->setText(ramped ? tr("Speed ramp active (speed now %1 % at the playhead). Choose \"Normal speed\" to remove it.")
                                       .arg(std::lround(c->speedAt(m_time) * 100))
                                 : tr("Ramps keep the clip length and change the speed smoothly inside it."));
    });
}

void ClipInspector::buildCompositingSection(bool adjustment)
{
    auto* g = section(tr("Compositing"), m_body);
    auto* f = form(g);
    auto* blend = new QComboBox(g);
    for (int i = 0; i <= int(BlendMode::Exclusion); ++i)
        blend->addItem(blendModeName(BlendMode(i)));
    f->addRow(tr("Blend mode"), blend);
    QComboBox* matte = nullptr;
    QCheckBox* motion = nullptr;
    QCheckBox* depth = nullptr;
    if (!adjustment) {
        matte = new QComboBox(g);
        for (int i = 0; i <= int(MatteMode::LumaInverted); ++i)
            matte->addItem(matteModeName(MatteMode(i)));
        matte->setToolTip(tr("Show this layer only where the layer directly above it is visible (or bright). "
                             "The matte layer itself is hidden."));
        motion = new QCheckBox(tr("Motion blur"), g);
        motion->setToolTip(tr("Smears fast movement like a real camera shutter (costs more to render)."));
        depth = new QCheckBox(tr("3D layer (depth + camera)"), g);
        f->addRow(tr("Track matte"), matte);
        f->addRow(QString(), motion);
        f->addRow(QString(), depth);
        const Clip* c = clip();
        if (c && LayerLook::fromJson(c->look).is3D)
            addRow(f, prop::PosZ, -100000, 100000, 1, QStringLiteral(" px"));
    }
    m_layout->addWidget(g);
    connect(blend, &QComboBox::activated, this, [this](int i) {
        if (m_project)
            layer_ops::setBlend(*m_project, m_clipId, BlendMode(i));
    });
    if (matte) {
        connect(matte, &QComboBox::activated, this, [this](int i) {
            if (m_project)
                layer_ops::setMatte(*m_project, m_clipId, MatteMode(i));
        });
        connect(motion, &QCheckBox::toggled, this, [this](bool on) {
            if (!m_refreshing && m_project)
                layer_ops::setMotionBlur(*m_project, m_clipId, on);
        });
        connect(depth, &QCheckBox::toggled, this, [this](bool on) {
            if (!m_refreshing && m_project)
                layer_ops::set3D(*m_project, m_clipId, on);
        });
    }
    m_refreshers.push_back([this, blend, matte, motion, depth] {
        const Clip* c = clip();
        if (!c)
            return;
        const LayerLook l = LayerLook::fromJson(c->look);
        const QSignalBlocker b1(blend);
        blend->setCurrentIndex(int(l.blend));
        if (matte) {
            const QSignalBlocker b2(matte), b3(motion), b4(depth);
            matte->setCurrentIndex(int(l.matte));
            motion->setChecked(l.motionBlur);
            depth->setChecked(l.is3D);
        }
    });
}

void ClipInspector::buildTransitionsSection()
{
    auto* g = section(tr("Transitions"), m_body);
    auto* outer = new QVBoxLayout(g);
    for (bool in : {true, false}) {
        auto* row = new QHBoxLayout;
        auto* type = new QComboBox(g);
        type->addItem(tr("None"), QString());
        for (const TransitionDef& d : transitionRegistry())
            type->addItem(d.name, d.id);
        auto* dur = new QDoubleSpinBox(g);
        dur->setRange(0.04, 10);
        dur->setSingleStep(0.1);
        dur->setSuffix(tr(" s"));
        dur->setKeyboardTracking(false);
        auto* dir = new QComboBox(g);
        dir->addItems({tr("← Left"), tr("→ Right"), tr("↑ Up"), tr("↓ Down")});
        // Two lines so it fits a narrow panel: "In [type]" / "[duration] [direction]".
        auto* label = new QLabel(in ? tr("In") : tr("Out"), g);
        label->setMinimumWidth(28);
        row->addWidget(label);
        row->addWidget(type, 1);
        outer->addLayout(row);
        auto* row2 = new QHBoxLayout;
        row2->addSpacing(32);
        row2->addWidget(dur, 1);
        row2->addWidget(dir, 1);
        outer->addLayout(row2);
        auto write = [this, in, type, dur, dir] {
            if (m_refreshing || !m_project)
                return;
            TransitionRef t;
            t.type = type->currentData().toString();
            t.duration = time::fromSeconds(dur->value());
            t.direction = dir->currentIndex();
            layer_ops::setTransition(*m_project, m_clipId, in, t);
        };
        connect(type, &QComboBox::activated, this, write);
        connect(dur, &QDoubleSpinBox::valueChanged, this, write);
        connect(dir, &QComboBox::activated, this, write);
        m_refreshers.push_back([this, in, type, dur, dir] {
            const Clip* c = clip();
            if (!c)
                return;
            const LayerLook l = LayerLook::fromJson(c->look);
            const TransitionRef& t = in ? l.in : l.out;
            const QSignalBlocker b1(type), b2(dur), b3(dir);
            type->setCurrentIndex(std::max(0, type->findData(t.active() ? t.type : QString())));
            dur->setValue(t.active() ? time::toSeconds(t.duration) : 0.5);
            dir->setCurrentIndex(t.direction);
            const TransitionDef* d = findTransition(t.type);
            dur->setEnabled(t.active());
            dir->setEnabled(d && d->directional);
        });
    }
    outer->addWidget(note(tr("In: from the clip just before on the same track (or from nothing). "
                             "Out: to nothing, at the end of the clip."), g));
    m_layout->addWidget(g);
}

void ClipInspector::buildMasksSection()
{
    const Clip* c = clip();
    if (!c)
        return;
    const LayerLook look = LayerLook::fromJson(c->look);
    auto* g = section(tr("Masks"), m_body);
    auto* outer = new QVBoxLayout(g);
    auto* buttons = new QHBoxLayout;
    auto* addRect = new QPushButton(tr("+ Rectangle"), g);
    auto* addEllipse = new QPushButton(tr("+ Ellipse"), g);
    auto* addPen = new QPushButton(tr("+ Pen"), g);
    addPen->setToolTip(tr("Draw a free shape on the monitor: click to add points, drag for curves, "
                          "click the first point (or press Enter) to finish"));
    buttons->addWidget(addRect);
    buttons->addWidget(addEllipse);
    buttons->addWidget(addPen);
    connect(addPen, &QPushButton::clicked, this, [this] { emit penMaskRequested(m_clipId); });
    buttons->addStretch(1);
    outer->addLayout(buttons);
    auto add = [this](MaskRef::Shape shape) {
        const Clip* cl = clip();
        if (!cl || !m_project)
            return;
        // Start at 60 % of the layer's size, centred.
        RenderContext ctx;
        ctx.canvas = QSize(m_project->settings().width, m_project->settings().height);
        if (const MediaItem* m = m_project->findMedia(cl->mediaId)) {
            MediaRef r;
            r.width = m->info.width;
            r.height = m->info.height;
            ctx.media.insert(m->id, r);
        }
        const QSizeF size = contentRect(ctx, *cl, m_time).size() * 0.6;
        layer_ops::addMask(*m_project, m_clipId, shape, size);
    };
    connect(addRect, &QPushButton::clicked, this, [add] { add(MaskRef::Shape::Rectangle); });
    connect(addEllipse, &QPushButton::clicked, this, [add] { add(MaskRef::Shape::Ellipse); });

    for (const MaskRef& m : look.masks) {
        auto* mg = section(m.shape == MaskRef::Shape::Path      ? tr("Path mask (%1 points)").arg(m.points.size())
                           : m.shape == MaskRef::Shape::Ellipse ? tr("Ellipse mask")
                                                                : tr("Rectangle mask"),
                           g);
        auto* f = form(mg);
        auto* top = new QHBoxLayout;
        auto* mode = new QComboBox(mg);
        mode->addItems({tr("Add"), tr("Subtract"), tr("Intersect")});
        mode->setCurrentIndex(int(m.mode));
        auto* invert = new QCheckBox(tr("Invert"), mg);
        invert->setChecked(m.invert);
        auto* remove = smallButton(QStringLiteral("✕"), tr("Remove this mask"), mg);
        top->addWidget(mode, 1);
        top->addWidget(invert);
        top->addWidget(remove);
        f->addRow(tr("Mode"), top);
        const std::tuple<const char*, const char*, double, double, double, const char*> rows[] = {
            {"x", "Position X", -20000, 20000, 1, " px"}, {"y", "Position Y", -20000, 20000, 1, " px"},
            {"w", "Width", 0, 40000, 1, " px"},           {"h", "Height", 0, 40000, 1, " px"},
            {"rotation", "Rotation", -36000, 36000, 1, "°"}, {"feather", "Feather", 0, 1000, 0.5, " px"},
            {"opacity", "Opacity", 0, 100, 1, " %"}};
        for (const auto& [key, label, mn, mx, st, suf] : rows)
            if (m.shape != MaskRef::Shape::Path || (qstrcmp(key, "w") != 0 && qstrcmp(key, "h") != 0))
                addRow(f, maskPropertyName(m.uid, QString::fromLatin1(key)), mn, mx, st, QString::fromLatin1(suf),
                   tr(label));
        outer->addWidget(mg);
        const QString uid = m.uid;
        auto writeOpts = [this, uid, mode, invert] {
            if (!m_refreshing && m_project)
                layer_ops::setMaskOptions(*m_project, m_clipId, uid, MaskRef::Mode(mode->currentIndex()),
                                          invert->isChecked());
        };
        connect(mode, &QComboBox::activated, this, writeOpts);
        connect(invert, &QCheckBox::toggled, this, writeOpts);
        connect(remove, &QToolButton::clicked, this, [this, uid] {
            if (m_project)
                layer_ops::removeMask(*m_project, m_clipId, uid);
        });
    }
    if (look.masks.isEmpty())
        outer->addWidget(note(tr("Masks show only part of the layer (soft edges with Feather)."), g));
    m_layout->addWidget(g);
}

void ClipInspector::buildEffectsSection()
{
    const Clip* c = clip();
    if (!c)
        return;
    const LayerLook look = LayerLook::fromJson(c->look);
    auto* g = section(tr("Effects"), m_body);
    auto* outer = new QVBoxLayout(g);
    if (look.effects.isEmpty())
        outer->addWidget(note(tr("No effects. Double-click an effect in the Effects panel, or drag it onto the clip."), g));

    for (int idx = 0; idx < look.effects.size(); ++idx) {
        const EffectRef& e = look.effects[idx];
        const EffectDef* def = findEffect(e.type);
        auto* eg = section(def ? def->name : e.type, g);
        auto* f = form(eg);
        auto* head = new QHBoxLayout;
        auto* on = new QCheckBox(tr("On"), eg);
        on->setChecked(e.enabled);
        auto* up = smallButton(QStringLiteral("▲"), tr("Apply earlier"), eg);
        auto* down = smallButton(QStringLiteral("▼"), tr("Apply later"), eg);
        auto* remove = smallButton(QStringLiteral("✕"), tr("Remove effect"), eg);
        up->setEnabled(idx > 0);
        down->setEnabled(idx + 1 < look.effects.size());
        head->addWidget(on);
        head->addStretch(1);
        head->addWidget(up);
        head->addWidget(down);
        head->addWidget(remove);
        f->addRow(head);
        const QString uid = e.uid;
        connect(on, &QCheckBox::toggled, this, [this, uid](bool v) {
            if (!m_refreshing && m_project)
                layer_ops::setEffectEnabled(*m_project, m_clipId, uid, v);
        });
        connect(up, &QToolButton::clicked, this, [this, uid] { layer_ops::moveEffect(*m_project, m_clipId, uid, -1); });
        connect(down, &QToolButton::clicked, this, [this, uid] { layer_ops::moveEffect(*m_project, m_clipId, uid, 1); });
        connect(remove, &QToolButton::clicked, this, [this, uid] { layer_ops::removeEffect(*m_project, m_clipId, uid); });
        if (!def) {
            f->addRow(note(tr("Unknown effect (made by a newer version?)."), eg));
            outer->addWidget(eg);
            continue;
        }
        for (const ParamDef& p : def->params)
            addRow(f, effectPropertyName(uid, p.key), p.min, p.max, p.step, p.suffix, p.label);
        for (const SettingDef& sd : def->settings) {
            const QString key = sd.key;
            const QString current = e.settings.value(key).toString(sd.def);
            if (sd.kind == SettingDef::Kind::Colour) {
                auto* b = new QToolButton(eg);
                b->setFixedSize(60, 22);
                const QColor col = QColor::fromRgba(colorFromString(current, 0xFFFFFFFF));
                b->setStyleSheet(QStringLiteral("QToolButton{background:%1; border:1px solid #555; border-radius:3px;}")
                                     .arg(col.name(QColor::HexArgb)));
                connect(b, &QToolButton::clicked, this, [this, uid, key, col] {
                    const QColor chosen = QColorDialog::getColor(col, this, tr("Choose Colour"), QColorDialog::ShowAlphaChannel);
                    if (chosen.isValid())
                        layer_ops::setEffectSetting(*m_project, m_clipId, uid, key, colorToString(chosen.rgba()));
                });
                f->addRow(sd.label, b);
            } else if (sd.kind == SettingDef::Kind::Choice) {
                auto* cb = new QComboBox(eg);
                cb->addItems(sd.choices);
                cb->setCurrentIndex(current.toInt());
                connect(cb, &QComboBox::activated, this, [this, uid, key](int i) {
                    layer_ops::setEffectSetting(*m_project, m_clipId, uid, key, QString::number(i));
                });
                f->addRow(sd.label, cb);
            } else { // File (LUT)
                auto* row = new QHBoxLayout;
                auto* path = new QLineEdit(current, eg);
                path->setReadOnly(true);
                path->setPlaceholderText(tr("No file chosen"));
                auto* browse = new QPushButton(tr("Browse…"), eg);
                row->addWidget(path, 1);
                row->addWidget(browse);
                f->addRow(sd.label, row);
                int n = 0;
                QVector<float> lutData;
                QString err;
                if (!loadCubeLut(current, &n, &lutData, &err))
                    f->addRow(note(err, eg));
                else
                    f->addRow(note(tr("%1×%1×%1 LUT loaded.").arg(n), eg));
                connect(browse, &QPushButton::clicked, this, [this, uid, key, path] {
                    const QString file = QFileDialog::getOpenFileName(this, tr("Choose LUT"), path->text(),
                                                                      tr("3D LUT (*.cube)"));
                    if (!file.isEmpty())
                        layer_ops::setEffectSetting(*m_project, m_clipId, uid, key, file);
                });
            }
        }
        outer->addWidget(eg);
    }
    m_layout->addWidget(g);
}

void ClipInspector::buildCameraSection()
{
    auto* g = section(tr("Camera"), m_body);
    auto* f = form(g);
    addRow(f, prop::CamX, -100000, 100000, 1, QStringLiteral(" px"));
    addRow(f, prop::CamY, -100000, 100000, 1, QStringLiteral(" px"));
    addRow(f, prop::CamZ, -100000, 100000, 1, QStringLiteral(" px"));
    addRow(f, prop::CamZoom, 50, 100000, 10, QStringLiteral(" px"));
    addRow(f, prop::CamFocus, 1, 100000, 10, QStringLiteral(" px"));
    addRow(f, prop::CamAperture, 0, 100, 1, QString());
    f->addRow(tr("Camera move"), motionRow(g, true));
    f->addRow(note(tr("The camera affects layers marked \"3D layer\" (Compositing section). Give them different "
                      "Depth (Z) values, then animate Camera X / Dolly for parallax. Aperture blurs layers "
                      "away from the focus distance."),
                   g));
    m_layout->addWidget(g);
}

} // namespace mf
