#include "ClipInspector.h"

#include "MotionPath.h"
#include "MotionPresets.h"
#include "Particles.h"
#include "Project.h"
#include "TimelineCommands.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonObject>
#include <QSignalBlocker>
#include <QJsonArray>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QCoreApplication>
#include <QAbstractSpinBox>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <cmath>

namespace mf {

namespace {
const QColor kKeyOn(0xff, 0xa7, 0x26);
const QColor kKeyOff(0x6c, 0x6f, 0x76);

struct EasingChoice {
    QString name;
    Easing easing;
};
const QVector<EasingChoice>& easingChoices()
{
    static const QVector<EasingChoice> c = {
        {QStringLiteral("Ease Out"), Easing::easeOut()},   {QStringLiteral("Ease In-Out"), Easing::easeInOut()},
        {QStringLiteral("Ease In"), Easing::easeIn()},     {QStringLiteral("Back Out (overshoot)"), Easing::backOut()},
        {QStringLiteral("Expo Out"), Easing::expoOut()},   {QStringLiteral("Linear"), Easing::linear()},
    };
    return c;
}

QGroupBox* group(const QString& title, QWidget* parent)
{
    auto* g = new QGroupBox(title, parent);
    return g;
}

QFormLayout* formFor(QGroupBox* g)
{
    auto* f = new QFormLayout(g);
    f->setLabelAlignment(Qt::AlignRight);
    f->setHorizontalSpacing(8);
    f->setVerticalSpacing(4);
    return f;
}
} // namespace

// ================================================================ row
PropertyRow::PropertyRow(const QString& property, double min, double max, double step, const QString& suffix,
                         QWidget* parent)
    : QWidget(parent), m_property(property)
{
    m_key = new QToolButton(this);
    m_key->setAutoRaise(true);
    m_key->setFixedSize(22, 22);
    m_key->setContextMenuPolicy(Qt::CustomContextMenu);
    m_spin = new QDoubleSpinBox(this);
    m_spin->setRange(min, max);
    m_spin->setSingleStep(step);
    m_spin->setDecimals(step < 1 ? 2 : 1);
    m_spin->setSuffix(suffix);
    m_spin->setKeyboardTracking(false); // commit on Enter / arrows, not every keystroke
    m_spin->setAccelerated(true);
    auto* l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(4);
    l->addWidget(m_key);
    l->addWidget(m_spin, 1);
    connect(m_spin, &QDoubleSpinBox::valueChanged, this, [this](double v) { emit edited(m_property, v); });
    connect(m_key, &QToolButton::clicked, this, [this] { emit keyClicked(m_property); });
    connect(m_key, &QToolButton::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu m(this);
        m.addAction(tr("Stop Animating (keep current value)"), this, [this] { emit stopAnimating(m_property); });
        m.exec(m_key->mapToGlobal(pos));
    });
    setState(0, false, false);
}

void PropertyRow::setKeyframeable(bool on)
{
    m_key->setVisible(on);
}

void PropertyRow::setState(double value, bool animated, bool keyHere)
{
    const QSignalBlocker block(m_spin);
    if (!m_spin->hasFocus() || std::abs(m_spin->value() - value) > 1e-9)
        m_spin->setValue(value);
    // Called on every playhead move: only touch the button when its state
    // changes (setStyleSheet re-polishes the widget and is expensive).
    const int state = (animated ? 1 : 0) | (keyHere ? 2 : 0);
    if (state == m_keyState)
        return;
    m_keyState = state;
    m_key->setText(keyHere ? QStringLiteral("◆") : QStringLiteral("◇"));
    m_key->setStyleSheet(QStringLiteral("QToolButton{color:%1; font-size:14px;}")
                             .arg((animated ? kKeyOn : kKeyOff).name()));
    m_key->setToolTip(!animated ? tr("Animate this property (adds a keyframe at the playhead)")
                      : keyHere ? tr("Remove the keyframe at the playhead (right-click: stop animating)")
                                : tr("Add a keyframe at the playhead (right-click: stop animating)"));
}

// ========================================================== inspector
ClipInspector::ClipInspector(QWidget* parent) : QWidget(parent)
{
    m_title = new QLabel(this);
    m_title->setStyleSheet(QStringLiteral("font-weight:600; font-size:13px; padding:6px 8px;"));
    auto* scroll = new QScrollArea(this);
    m_scroll = scroll;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // content follows the panel width
    m_body = new QWidget;
    m_layout = new QVBoxLayout(m_body);
    m_layout->setContentsMargins(8, 0, 8, 8);
    scroll->setWidget(m_body);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(m_title);
    outer->addWidget(scroll, 1);

    m_textTimer.setSingleShot(true);
    m_textTimer.setInterval(350);
    connect(&m_textTimer, &QTimer::timeout, this, [this] {
        if (!m_textEdit)
            return;
        const QString text = m_textEdit->toPlainText();
        editContent(QStringLiteral("text"), [&](QJsonObject& o) { o[QStringLiteral("text")] = text; });
    });
}

const Clip* ClipInspector::clip() const
{
    return m_project ? m_project->timeline()->findClip(m_clipId) : nullptr;
}

void ClipInspector::setClip(Project* project, const QString& clipId)
{
    if (m_project && m_project != project)
        disconnect(m_project->timeline(), nullptr, this, nullptr);
    if (project && m_project != project)
        connect(project->timeline(), &Timeline::changed, this, [this] {
            if (!clip()) {
                m_clipId.clear();
                rebuild();
            } else if (int(clip()->kind) != m_builtKind || structureSignature(*clip()) != m_builtSignature) {
                rebuild();
            } else {
                refresh();
            }
        });
    m_project = project;
    m_clipId = clipId;
    m_builtKind = -1;
    rebuild();
}

void ClipInspector::setTime(Flicks t)
{
    // Keyframes are placed on the frame grid, like the playhead after a seek.
    if (m_project) {
        const Flicks fd = time::frameDuration(m_project->settings().frameRate);
        t = Flicks(std::llround(double(t) / double(fd))) * fd;
    }
    if (t == m_time)
        return;
    m_time = t;
    refresh();
}

PropertyRow* ClipInspector::addRow(QFormLayout* form, const QString& property, double min, double max, double step,
                                   const QString& suffix, const QString& label)
{
    auto* row = new PropertyRow(property, min, max, step, suffix, m_body);
    form->addRow(label.isEmpty() ? prop::displayName(property) : label, row);
    m_rows.push_back(row);
    connect(row, &PropertyRow::edited, this, [this](const QString& p, double v) {
        if (!m_refreshing && m_project)
            timeline_ops::setProperty(*m_project, m_clipId, p, m_time, v);
    });
    connect(row, &PropertyRow::keyClicked, this, [this](const QString& p) {
        const Clip* c = clip();
        if (!c || !m_project)
            return;
        m_project->undoStack()->breakMerge();
        if (!c->props.value(p).animated())
            timeline_ops::setAnimated(*m_project, m_clipId, p, m_time, true);
        else
            timeline_ops::toggleKeyframe(*m_project, m_clipId, p, m_time);
    });
    connect(row, &PropertyRow::stopAnimating, this, [this](const QString& p) {
        if (m_project)
            timeline_ops::setAnimated(*m_project, m_clipId, p, m_time, false);
    });
    return row;
}

void ClipInspector::editContent(const QString& field, const std::function<void(QJsonObject&)>& change, bool merge)
{
    if (m_refreshing || !m_project)
        return;
    timeline_ops::updateClip(
        *m_project, m_clipId,
        [&](Clip& c) {
            QJsonObject o = c.content;
            change(o);
            c.content = o;
        },
        tr("Change %1").arg(field), merge ? m_clipId + QStringLiteral("/content/") + field : QString());
}

QToolButton* ClipInspector::colourButton(const QString& field)
{
    auto* b = new QToolButton(m_body);
    b->setFixedSize(60, 22);
    auto paint = [b](quint32 argb) {
        const QColor c = QColor::fromRgba(argb);
        const QString css = QStringLiteral("QToolButton{background:%1; border:1px solid #555; border-radius:3px;}")
                                .arg(c.alpha() == 0 ? QStringLiteral("transparent") : c.name(QColor::HexArgb));
        if (b->styleSheet() != css) // refreshed on every playhead move; restyling is expensive
            b->setStyleSheet(css);
        b->setToolTip(c.alpha() == 0 ? tr("None (click to choose)") : c.name(QColor::HexArgb));
    };
    connect(b, &QToolButton::clicked, this, [this, field, paint] {
        const Clip* c = clip();
        if (!c)
            return;
        const quint32 cur = colorFromString(c->content.value(field).toString(), 0xFFFFFFFF);
        const QColor chosen = QColorDialog::getColor(QColor::fromRgba(cur), this, tr("Choose Colour"),
                                                     QColorDialog::ShowAlphaChannel);
        if (!chosen.isValid())
            return;
        editContent(field, [&](QJsonObject& o) { o[field] = colorToString(chosen.rgba()); }, false);
        paint(chosen.rgba());
    });
    m_refreshers.push_back([this, field, paint] {
        if (const Clip* c = clip())
            paint(colorFromString(c->content.value(field).toString(), 0));
    });
    return b;
}

void ClipInspector::rebuild()
{
    // Clear previous widgets.
    m_rows.clear();
    m_refreshers.clear();
    m_textEdit = nullptr;
    while (QLayoutItem* it = m_layout->takeAt(0)) {
        if (it->widget())
            it->widget()->deleteLater();
        delete it;
    }
    const Clip* c = clip();
    if (!c) {
        m_title->setText(tr("No clip selected"));
        m_builtKind = -1;
        return;
    }
    m_builtKind = int(c->kind);
    m_builtSignature = structureSignature(*c);
    QString name = clipKindName(c->kind);
    if (c->kind == ClipKind::Media)
        if (const MediaItem* m = m_project->findMedia(c->mediaId))
            name = m->displayName();
    m_title->setText(name);

    QString trackId;
    m_project->timeline()->findClip(m_clipId, &trackId);
    const bool isVideo = m_project->timeline()->track(trackId)->type == TrackType::Video;
    if (!isVideo) {
        buildAudioSection();
        m_layout->addStretch(1);
        refresh();
        return;
    }

    if (c->kind == ClipKind::Camera) {
        buildCameraSection();
        m_layout->addStretch(1);
        refresh();
        return;
    }
    if (c->kind == ClipKind::Text)
        buildTextSection();
    if (c->kind == ClipKind::Shape)
        buildShapeSection();
    if (c->kind == ClipKind::Solid)
        buildSolidSection();
    if (c->kind == ClipKind::Particles)
        buildParticlesSection();

    auto* tg = group(tr("Transform"), m_body);
    auto* tf = formFor(tg);
    addRow(tf, prop::PosX, -20000, 20000, 1, QStringLiteral(" px"));
    addRow(tf, prop::PosY, -20000, 20000, 1, QStringLiteral(" px"));
    addRow(tf, prop::ScaleX, -10000, 10000, 1, QStringLiteral(" %"));
    addRow(tf, prop::ScaleY, -10000, 10000, 1, QStringLiteral(" %"));
    addRow(tf, prop::Rotation, -36000, 36000, 1, QStringLiteral("°"));
    addRow(tf, prop::Opacity, 0, 100, 1, QStringLiteral(" %"));
    addRow(tf, prop::AnchorX, -20000, 20000, 1, QStringLiteral(" px"));
    addRow(tf, prop::AnchorY, -20000, 20000, 1, QStringLiteral(" px"));

    tf->addRow(tr("Motion"), motionRow(tg, false));
    // Motion path: curved movement between position keys (edit on the monitor).
    {
        auto* pathRow = new QWidget(tg);
        auto* h = new QHBoxLayout(pathRow);
        h->setContentsMargins(0, 0, 0, 0);
        auto* smooth = new QToolButton(pathRow);
        smooth->setText(tr("Smooth Path"));
        smooth->setToolTip(tr("Curved movement through the position keyframes. Drag the orange handles on the "
                              "monitor to shape it (Alt-drag a point to pull out handles)."));
        auto* straight = new QToolButton(pathRow);
        straight->setText(tr("Straight"));
        straight->setToolTip(tr("Straight lines between the position keyframes"));
        auto* orient = new QCheckBox(tr("Orient along path"), pathRow);
        orient->setToolTip(tr("Turns the layer to face the direction it moves"));
        h->addWidget(smooth);
        h->addWidget(straight);
        h->addWidget(orient, 1);
        tf->addRow(tr("Path"), pathRow);
        connect(smooth, &QToolButton::clicked, this, [this] {
            if (m_project)
                timeline_ops::updateClip(*m_project, m_clipId, [](Clip& c) { smoothMotionPath(c); },
                                         tr("Smooth Motion Path"));
        });
        connect(straight, &QToolButton::clicked, this, [this] {
            if (m_project)
                timeline_ops::updateClip(*m_project, m_clipId, [](Clip& c) { straightMotionPath(c); },
                                         tr("Straight Motion Path"));
        });
        connect(orient, &QCheckBox::toggled, this, [this](bool on) {
            if (!m_project || m_refreshing)
                return;
            timeline_ops::updateClip(*m_project, m_clipId, [on](Clip& c) {
                if (on) {
                    Property p;
                    p.value = 1;
                    c.props[prop::AutoOrient] = p;
                } else {
                    c.props.remove(prop::AutoOrient);
                }
            }, on ? tr("Orient Along Path") : tr("Stop Orienting Along Path"));
        });
        m_refreshers.push_back([this, smooth, straight, orient] {
            const Clip* c = clip();
            if (!c)
                return;
            const bool keys = motionPathKeys(*c).size() >= 2;
            smooth->setEnabled(keys);
            straight->setEnabled(keys && hasMotionPath(*c));
            const QSignalBlocker b(orient);
            orient->setChecked(c->props.value(prop::AutoOrient).value >= 0.5);
        });
    }
    m_layout->addWidget(tg);

    if (c->kind == ClipKind::Media) {
        auto* cg = group(tr("Crop"), m_body);
        auto* cf = formFor(cg);
        for (const QString& p : {prop::CropL, prop::CropR, prop::CropT, prop::CropB})
            addRow(cf, p, 0, 100, 0.5, QStringLiteral(" %"));
        m_layout->addWidget(cg);
        buildTimeSection();
    }
    const bool adjustment = c->kind == ClipKind::Adjustment;
    buildCompositingSection(adjustment);
    if (!adjustment)
        buildTransitionsSection();
    buildMasksSection();
    buildEffectsSection();

    // Parent
    auto* pg = group(tr("Parent"), m_body);
    auto* pf = formFor(pg);
    auto* parent = new QComboBox(pg);
    pf->addRow(tr("Follow"), parent);
    auto* pnote = new QLabel(tr("A child moves, scales and rotates with its parent."), pg);
    pnote->setWordWrap(true);
    pnote->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    pf->addRow(pnote);
    m_layout->addWidget(pg);
    m_refreshers.push_back([this, parent] {
        const Clip* c = clip();
        if (!c)
            return;
        const QSignalBlocker block(parent);
        // Refreshed on every playhead move: rebuild the list only when the
        // timeline changed (it lists every video clip, slow in big projects).
        const quint64 rev = m_project->timeline()->revision();
        if (parent->property("rev").toULongLong() == rev && parent->property("for").toString() == c->id) {
            parent->setCurrentIndex(std::max(0, parent->findData(c->parentId)));
            return;
        }
        parent->setProperty("rev", rev);
        parent->setProperty("for", c->id);
        parent->clear();
        parent->addItem(tr("None"), QString());
        for (const Track& t : m_project->timeline()->tracks()) {
            if (t.type != TrackType::Video)
                continue;
            for (const Clip& o : t.clips) {
                if (o.id == c->id)
                    continue;
                QString label = clipKindName(o.kind);
                if (o.kind == ClipKind::Media)
                    if (const MediaItem* m = m_project->findMedia(o.mediaId))
                        label = m->displayName();
                if (o.kind == ClipKind::Text)
                    label = QStringLiteral("T: ") + TextStyle::fromJson(o.content).text.left(20);
                parent->addItem(QStringLiteral("%1 (%2)").arg(label, t.name), o.id);
            }
        }
        parent->setCurrentIndex(std::max(0, parent->findData(c->parentId)));
    });
    connect(parent, &QComboBox::activated, this, [this, parent](int i) {
        if (m_project && !timeline_ops::setParent(*m_project, m_clipId, parent->itemData(i).toString()))
            refresh(); // refused (cycle): show the real value again
    });

    m_layout->addStretch(1);

    // The mouse wheel scrolls the panel; it only changes a value after the
    // field has been clicked (prevents accidental edits while scrolling).
    for (QWidget* w : m_body->findChildren<QWidget*>()) {
        if (qobject_cast<QAbstractSpinBox*>(w) || qobject_cast<QComboBox*>(w)) {
            w->setFocusPolicy(Qt::StrongFocus);
            w->installEventFilter(this);
        }
        // Drop-downs shrink to the panel instead of widening it (content
        // wider than the panel would be cut off on the right).
        if (auto* cb = qobject_cast<QComboBox*>(w)) {
            cb->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
            cb->setMinimumContentsLength(4);
            cb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        }
        if (auto* sb = qobject_cast<QAbstractSpinBox*>(w))
            sb->setMinimumWidth(60);
    }
    refresh();
}

bool ClipInspector::eventFilter(QObject* obj, QEvent* e)
{
    if (e->type() == QEvent::Wheel) {
        auto* w = qobject_cast<QWidget*>(obj);
        if (w && !w->hasFocus() && m_scroll) {
            QCoreApplication::sendEvent(m_scroll->verticalScrollBar(), e);
            return true;
        }
    }
    return QWidget::eventFilter(obj, e);
}

void ClipInspector::buildAnimationBox(const QString& field, const QString& title)
{
    auto* g = group(title, m_body);
    auto* f = formFor(g);
    auto* type = new QComboBox(g);
    for (int t = 0; t <= int(TextAnimation::Type::Glitch); ++t)
        type->addItem(TextAnimation::typeName(TextAnimation::Type(t)), t);
    auto* unit = new QComboBox(g);
    unit->addItems({tr("Character"), tr("Word"), tr("Line")});
    auto* order = new QComboBox(g);
    order->addItems({tr("Forward"), tr("Backward"), tr("From centre"), tr("Random")});
    auto* dur = new QDoubleSpinBox(g);
    dur->setRange(0.05, 10);
    dur->setSingleStep(0.05);
    dur->setSuffix(tr(" s"));
    dur->setKeyboardTracking(false);
    auto* stagger = new QDoubleSpinBox(g);
    stagger->setRange(0, 2);
    stagger->setSingleStep(0.01);
    stagger->setDecimals(3);
    stagger->setSuffix(tr(" s"));
    stagger->setKeyboardTracking(false);
    auto* easing = new QComboBox(g);
    for (const EasingChoice& e : easingChoices())
        easing->addItem(e.name);
    f->addRow(tr("Style"), type);
    f->addRow(tr("By"), unit);
    f->addRow(tr("Order"), order);
    f->addRow(tr("Duration"), dur);
    f->addRow(tr("Stagger"), stagger);
    f->addRow(tr("Easing"), easing);
    m_layout->addWidget(g);

    auto write = [this, field, type, unit, order, dur, stagger, easing] {
        TextAnimation a;
        a.type = TextAnimation::Type(type->currentData().toInt());
        a.unit = TextAnimation::Unit(unit->currentIndex());
        a.order = TextAnimation::Order(order->currentIndex());
        a.duration = dur->value();
        a.stagger = stagger->value();
        a.easing = easingChoices().value(easing->currentIndex()).easing;
        editContent(field, [&](QJsonObject& o) { o[field] = a.toJson(); });
    };
    for (QComboBox* cb : {type, unit, order, easing})
        connect(cb, &QComboBox::activated, this, write);
    connect(dur, &QDoubleSpinBox::valueChanged, this, write);
    connect(stagger, &QDoubleSpinBox::valueChanged, this, write);
    m_refreshers.push_back([this, field, type, unit, order, dur, stagger, easing] {
        const Clip* c = clip();
        if (!c)
            return;
        const TextStyle s = TextStyle::fromJson(c->content);
        const TextAnimation& a = field == QLatin1String("in") ? s.in : s.out;
        const QSignalBlocker b1(type), b2(unit), b3(order), b4(dur), b5(stagger), b6(easing);
        type->setCurrentIndex(type->findData(int(a.type)));
        unit->setCurrentIndex(int(a.unit));
        order->setCurrentIndex(int(a.order));
        dur->setValue(a.duration);
        stagger->setValue(a.stagger);
        int ei = 0;
        for (int i = 0; i < easingChoices().size(); ++i)
            if (easingChoices()[i].easing == a.easing)
                ei = i;
        easing->setCurrentIndex(ei);
        const bool on = a.type != TextAnimation::Type::None;
        for (QWidget* w : std::initializer_list<QWidget*>{unit, order, dur, stagger, easing})
            w->setEnabled(on);
    });
}

void ClipInspector::buildTextSection()
{
    auto* g = group(tr("Text"), m_body);
    auto* f = formFor(g);
    m_textEdit = new QPlainTextEdit(g);
    m_textEdit->setFixedHeight(64);
    m_textEdit->setPlaceholderText(tr("Type your text (Enter = new line)"));
    connect(m_textEdit, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_refreshing)
            m_textTimer.start();
    });
    auto* font = new QFontComboBox(g);
    // The font list is wide by default; let it shrink to the panel width.
    font->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    font->setMinimumContentsLength(8);
    font->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    auto* size = new QDoubleSpinBox(g);
    size->setRange(4, 2000);
    size->setSuffix(tr(" px"));
    size->setKeyboardTracking(false);
    auto* weight = new QComboBox(g);
    const QList<std::pair<QString, int>> weights = {{tr("Light"), 300}, {tr("Regular"), 400}, {tr("Medium"), 500},
                                                    {tr("Bold"), 700}, {tr("Black"), 900}};
    for (const auto& [n, w] : weights)
        weight->addItem(n, w);
    auto* italic = new QCheckBox(tr("Italic"), g);
    auto* align = new QComboBox(g);
    align->addItems({tr("Left"), tr("Centre"), tr("Right")});
    auto* spacing = new QDoubleSpinBox(g);
    spacing->setRange(0.3, 5);
    spacing->setSingleStep(0.05);
    spacing->setKeyboardTracking(false);
    auto* strokeW = new QDoubleSpinBox(g);
    strokeW->setRange(0, 200);
    strokeW->setSuffix(tr(" px"));
    strokeW->setKeyboardTracking(false);

    f->addRow(m_textEdit);
    f->addRow(tr("Font"), font);
    f->addRow(tr("Size"), size);
    auto* wrow = new QHBoxLayout;
    wrow->addWidget(weight, 1);
    wrow->addWidget(italic);
    f->addRow(tr("Weight"), wrow);
    f->addRow(tr("Align"), align);
    f->addRow(tr("Line spacing"), spacing);
    f->addRow(tr("Fill"), colourButton(QStringLiteral("fill")));
    auto* srow = new QHBoxLayout;
    srow->addWidget(colourButton(QStringLiteral("stroke")));
    srow->addWidget(strokeW, 1);
    f->addRow(tr("Outline"), srow);
    addRow(f, prop::Tracking, -200, 2000, 0.5, QStringLiteral(" px"));
    m_layout->addWidget(g);

    connect(font, &QFontComboBox::currentFontChanged, this, [this](const QFont& fnt) {
        editContent(QStringLiteral("family"), [&](QJsonObject& o) { o[QStringLiteral("family")] = fnt.family(); }, false);
    });
    connect(size, &QDoubleSpinBox::valueChanged, this,
            [this](double v) { editContent(QStringLiteral("size"), [&](QJsonObject& o) { o[QStringLiteral("size")] = v; }); });
    connect(weight, &QComboBox::activated, this, [this, weight](int i) {
        editContent(QStringLiteral("weight"), [&](QJsonObject& o) { o[QStringLiteral("weight")] = weight->itemData(i).toInt(); }, false);
    });
    connect(italic, &QCheckBox::toggled, this, [this](bool on) {
        editContent(QStringLiteral("italic"), [&](QJsonObject& o) { o[QStringLiteral("italic")] = on; }, false);
    });
    connect(align, &QComboBox::activated, this, [this](int i) {
        editContent(QStringLiteral("align"), [&](QJsonObject& o) { o[QStringLiteral("align")] = i; }, false);
    });
    connect(spacing, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        editContent(QStringLiteral("lineSpacing"), [&](QJsonObject& o) { o[QStringLiteral("lineSpacing")] = v; });
    });
    connect(strokeW, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        editContent(QStringLiteral("strokeWidth"), [&](QJsonObject& o) {
            o[QStringLiteral("strokeWidth")] = v;
            // Turning an outline on with no colour picked: default to black.
            if (v > 0 && colorFromString(o.value(QStringLiteral("stroke")).toString(), 0) >> 24 == 0)
                o[QStringLiteral("stroke")] = colorToString(0xFF000000);
        });
    });
    m_refreshers.push_back([this, font, size, weight, italic, align, spacing, strokeW] {
        const Clip* c = clip();
        if (!c)
            return;
        const TextStyle s = TextStyle::fromJson(c->content);
        const QSignalBlocker b1(font), b2(size), b3(weight), b4(italic), b5(align), b6(spacing), b7(strokeW),
            b8(m_textEdit);
        if (!m_textEdit->hasFocus() && m_textEdit->toPlainText() != s.text)
            m_textEdit->setPlainText(s.text);
        font->setCurrentFont(QFont(s.family));
        size->setValue(s.size);
        weight->setCurrentIndex(std::max(0, weight->findData(s.weight)));
        italic->setChecked(s.italic);
        align->setCurrentIndex(s.align);
        spacing->setValue(s.lineSpacing);
        strokeW->setValue(s.strokeWidth);
    });

    buildTextStyleBox();
    buildAnimationBox(QStringLiteral("in"), tr("Animate In"));
    buildAnimationBox(QStringLiteral("out"), tr("Animate Out"));
}

void ClipInspector::buildShapeSection()
{
    auto* g = group(tr("Shape"), m_body);
    auto* f = formFor(g);
    auto* type = new QComboBox(g);
    for (int t = 0; t <= int(ShapeStyle::Type::Star); ++t)
        type->addItem(ShapeStyle::typeName(ShapeStyle::Type(t)));
    auto num = [g](double min, double max, double step, const QString& suffix) {
        auto* s = new QDoubleSpinBox(g);
        s->setRange(min, max);
        s->setSingleStep(step);
        s->setSuffix(suffix);
        s->setKeyboardTracking(false);
        return s;
    };
    auto* w = num(1, 20000, 1, tr(" px"));
    auto* h = num(1, 20000, 1, tr(" px"));
    auto* corner = num(0, 10000, 1, tr(" px"));
    auto* points = new QSpinBox(g);
    points->setRange(3, 64);
    points->setKeyboardTracking(false);
    auto* inner = num(0.05, 1, 0.05, QString());
    auto* strokeW = num(0, 500, 1, tr(" px"));
    f->addRow(tr("Type"), type);
    f->addRow(tr("Width"), w);
    f->addRow(tr("Height"), h);
    f->addRow(tr("Corner radius"), corner);
    f->addRow(tr("Points / sides"), points);
    f->addRow(tr("Star inner size"), inner);
    f->addRow(tr("Fill"), colourButton(QStringLiteral("fill")));
    auto* srow = new QHBoxLayout;
    srow->addWidget(colourButton(QStringLiteral("stroke")));
    srow->addWidget(strokeW, 1);
    f->addRow(tr("Outline"), srow);
    addRow(f, prop::TrimStart, 0, 100, 1, QStringLiteral(" %"));
    addRow(f, prop::TrimEnd, 0, 100, 1, QStringLiteral(" %"));
    auto* note = new QLabel(tr("Animate Trim End from 0 % to 100 % for a draw-on effect."), g);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    f->addRow(note);
    m_layout->addWidget(g);

    auto field = [this](const QString& key, double v) {
        editContent(key, [&](QJsonObject& o) { o[key] = v; });
    };
    connect(type, &QComboBox::activated, this, [this](int i) {
        editContent(QStringLiteral("type"), [&](QJsonObject& o) { o[QStringLiteral("type")] = i; }, false);
    });
    connect(w, &QDoubleSpinBox::valueChanged, this, [field](double v) { field(QStringLiteral("width"), v); });
    connect(h, &QDoubleSpinBox::valueChanged, this, [field](double v) { field(QStringLiteral("height"), v); });
    connect(corner, &QDoubleSpinBox::valueChanged, this, [field](double v) { field(QStringLiteral("corner"), v); });
    connect(points, &QSpinBox::valueChanged, this, [field](int v) { field(QStringLiteral("points"), v); });
    connect(inner, &QDoubleSpinBox::valueChanged, this, [field](double v) { field(QStringLiteral("innerRatio"), v); });
    connect(strokeW, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        editContent(QStringLiteral("strokeWidth"), [&](QJsonObject& o) {
            o[QStringLiteral("strokeWidth")] = v;
            if (v > 0 && colorFromString(o.value(QStringLiteral("stroke")).toString(), 0) >> 24 == 0)
                o[QStringLiteral("stroke")] = colorToString(0xFFFFFFFF);
        });
    });
    m_refreshers.push_back([this, type, w, h, corner, points, inner, strokeW] {
        const Clip* c = clip();
        if (!c)
            return;
        const ShapeStyle s = ShapeStyle::fromJson(c->content);
        const QSignalBlocker b1(type), b2(w), b3(h), b4(corner), b5(points), b6(inner), b7(strokeW);
        type->setCurrentIndex(int(s.type));
        w->setValue(s.width);
        h->setValue(s.height);
        corner->setValue(s.corner);
        points->setValue(s.points);
        inner->setValue(s.innerRatio);
        strokeW->setValue(s.strokeWidth);
        corner->setEnabled(s.type == ShapeStyle::Type::Rectangle);
        points->setEnabled(s.type == ShapeStyle::Type::Polygon || s.type == ShapeStyle::Type::Star);
        inner->setEnabled(s.type == ShapeStyle::Type::Star);
    });
}

void ClipInspector::buildSolidSection()
{
    auto* g = group(tr("Solid Colour"), m_body);
    auto* f = formFor(g);
    f->addRow(tr("Colour"), colourButton(QStringLiteral("color")));
    m_layout->addWidget(g);
}

void ClipInspector::refresh()
{
    const Clip* c = clip();
    if (!c)
        return;
    m_refreshing = true;
    const Flicks st = c->sourceTime(m_time);
    const Flicks tol = time::frameDuration(m_project->settings().frameRate) / 2;
    for (PropertyRow* row : std::as_const(m_rows)) {
        const Property p = c->props.value(row->property(), Property{prop::defaultValue(row->property()), {}});
        row->setState(c->value(row->property(), m_time), p.animated(), p.keyIndexAt(st, tol) >= 0);
    }
    for (const auto& r : std::as_const(m_refreshers))
        r();
    m_refreshing = false;
}

void ClipInspector::buildAudioSection()
{
    auto* ag = group(tr("Audio"), m_body);
    auto* af = formFor(ag);
    addRow(af, prop::Volume, -60, 12, 0.5, tr(" dB"));
    addRow(af, prop::Pan, -100, 100, 1, QString())->spin()->setToolTip(tr("-100 = left, 0 = centre, 100 = right"));
    addRow(af, prop::FadeIn, 0, 60, 0.1, tr(" s"))->setKeyframeable(false);
    addRow(af, prop::FadeOut, 0, 60, 0.1, tr(" s"))->setKeyframeable(false);
    // Effects (applied before volume and fades)
    addRow(af, prop::LowCut, 0, 500, 10, tr(" Hz"))->setKeyframeable(false);
    addRow(af, prop::EqLow, -15, 15, 0.5, tr(" dB"))->setKeyframeable(false);
    addRow(af, prop::EqMid, -15, 15, 0.5, tr(" dB"))->setKeyframeable(false);
    addRow(af, prop::EqHigh, -15, 15, 0.5, tr(" dB"))->setKeyframeable(false);
    addRow(af, prop::Compressor, 0, 100, 5, QStringLiteral(" %"))->setKeyframeable(false);
    auto* fxRow = new QHBoxLayout;
    auto* voice = new QPushButton(tr("Voice Enhance"), ag);
    voice->setToolTip(tr("Clearer speech: removes rumble, adds presence and evens out the level"));
    auto* resetFx = new QPushButton(tr("Reset Effects"), ag);
    fxRow->addWidget(voice);
    fxRow->addWidget(resetFx);
    af->addRow(QString(), fxRow);
    auto setFx = [this](const QMap<QString, double>& values, const QString& text) {
        if (!m_project)
            return;
        timeline_ops::updateClip(*m_project, m_clipId, [&](Clip& c) {
            for (auto it = values.cbegin(); it != values.cend(); ++it) {
                if (it.value() == 0.0) {
                    c.props.remove(it.key());
                } else {
                    Property p;
                    p.value = it.value();
                    c.props[it.key()] = p;
                }
            }
        }, text);
        refresh();
    };
    connect(voice, &QPushButton::clicked, this, [setFx] {
        setFx({{prop::LowCut, 90}, {prop::EqLow, -2}, {prop::EqMid, 3}, {prop::EqHigh, 2}, {prop::Compressor, 50}},
              tr("Voice Enhance"));
    });
    connect(resetFx, &QPushButton::clicked, this, [setFx] {
        setFx({{prop::LowCut, 0}, {prop::EqLow, 0}, {prop::EqMid, 0}, {prop::EqHigh, 0}, {prop::Compressor, 0}},
              tr("Reset Audio Effects"));
    });
    auto* normalize = new QPushButton(tr("Normalize Loudness (−14 LUFS)"), ag);
    normalize->setToolTip(tr("Sets the volume so this clip is as loud as YouTube / Spotify expect, "
                             "with the peak kept below −1 dB."));
    af->addRow(QString(), normalize);
    auto* note = new QLabel(tr("Tip: drag the small handles at the top corners of an audio clip on the timeline to "
                               "fade. Click ◆ next to Volume to animate it. Timeline → Duck Music Under Voice lowers "
                               "selected music while people speak."), ag);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    af->addRow(note);
    connect(normalize, &QPushButton::clicked, this, [this] { emit normalizeRequested(m_clipId); });
    m_layout->addWidget(ag);
}

QWidget* ClipInspector::motionRow(QWidget* parent, bool camera)
{
    // One-click presets write ordinary keyframes (editable afterwards).
    auto* row = new QWidget(parent);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    auto* motion = new QComboBox(row);
    motion->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    motion->setMinimumContentsLength(8);
    for (const MotionPreset& mp : motionPresets()) {
        if (mp.camera != camera)
            continue;
        motion->addItem(mp.name, mp.id);
        motion->setItemData(motion->count() - 1, mp.description, Qt::ToolTipRole);
    }
    auto* strength = new QSpinBox(row);
    strength->setRange(10, 400);
    strength->setValue(100);
    strength->setSuffix(QStringLiteral(" %"));
    strength->setToolTip(tr("Strength of the movement"));
    auto* apply = new QToolButton(row);
    apply->setText(tr("Apply"));
    apply->setToolTip(camera ? tr("Replace the camera animation with this move (undoable)")
                             : tr("Replace this layer's transform animation with the preset (undoable)"));
    h->addWidget(motion, 1);
    h->addWidget(strength);
    h->addWidget(apply);
    connect(apply, &QToolButton::clicked, this, [this, motion, strength, camera] {
        if (!m_project)
            return;
        const QString id = motion->currentData().toString();
        const QSizeF canvas(m_project->settings().width, m_project->settings().height);
        const double k = strength->value() / 100.0;
        timeline_ops::updateClip(
            *m_project, m_clipId,
            [&](Clip& c) {
                if (camera)
                    applyMotionPreset(c, id, canvas, k);
                else
                    applyMotionPresetRelative(c, id, canvas, k);
            },
            tr("Apply Motion \"%1\"").arg(motion->currentText()));
    });
    return row;
}

void ClipInspector::buildTextStyleBox()
{
    auto* g = group(tr("Text Style"), m_body);
    auto* f = formFor(g);
    // Gradient fill
    auto* gradRow = new QHBoxLayout;
    gradRow->addWidget(colourButton(QStringLiteral("fill2")));
    auto* angle = new QDoubleSpinBox(g);
    angle->setRange(-360, 360);
    angle->setSuffix(QStringLiteral("°"));
    angle->setKeyboardTracking(false);
    angle->setToolTip(tr("Gradient direction: 90° = top to bottom, 0° = left to right"));
    gradRow->addWidget(angle, 1);
    auto* noGrad = new QToolButton(g);
    noGrad->setText(QStringLiteral("✕"));
    noGrad->setToolTip(tr("No gradient (solid fill)"));
    gradRow->addWidget(noGrad);
    f->addRow(tr("Gradient to"), gradRow);
    // Path
    auto* path = new QComboBox(g);
    path->addItems({tr("Straight"), tr("Arc"), tr("Wave")});
    auto num = [g](double min, double max, double step, const QString& suffix) {
        auto* s = new QDoubleSpinBox(g);
        s->setRange(min, max);
        s->setSingleStep(step);
        s->setSuffix(suffix);
        s->setKeyboardTracking(false);
        return s;
    };
    auto* radius = num(-20000, 20000, 10, tr(" px"));
    radius->setToolTip(tr("Positive: text arches over the top. Negative: text curves like a smile."));
    auto* amp = num(-2000, 2000, 1, tr(" px"));
    auto* wl = num(20, 20000, 10, tr(" px"));
    f->addRow(tr("Path"), path);
    f->addRow(tr("Arc radius"), radius);
    f->addRow(tr("Wave height"), amp);
    f->addRow(tr("Wave length"), wl);
    addRow(f, prop::PathOffset, -100000, 100000, 1, tr(" px"));
    auto* hint = new QLabel(tr("Animate Path Offset to make text travel along the arc or wave. Effects such as "
                               "Glow and Drop Shadow (Effects panel) also work on text."), g);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    f->addRow(hint);
    m_layout->addWidget(g);

    auto set = [this](const QString& key, const QJsonValue& v, bool merge = true) {
        editContent(key, [&](QJsonObject& o) { o[key] = v; }, merge);
    };
    connect(angle, &QDoubleSpinBox::valueChanged, this, [set](double v) { set(QStringLiteral("gradientAngle"), v); });
    connect(noGrad, &QToolButton::clicked, this, [this] {
        editContent(QStringLiteral("fill2"), [](QJsonObject& o) { o.remove(QStringLiteral("fill2")); }, false);
        refresh();
    });
    connect(path, &QComboBox::activated, this, [set](int i) { set(QStringLiteral("pathType"), i, false); });
    connect(radius, &QDoubleSpinBox::valueChanged, this, [set](double v) { set(QStringLiteral("pathRadius"), v); });
    connect(amp, &QDoubleSpinBox::valueChanged, this, [set](double v) { set(QStringLiteral("waveAmplitude"), v); });
    connect(wl, &QDoubleSpinBox::valueChanged, this, [set](double v) { set(QStringLiteral("waveLength"), v); });
    m_refreshers.push_back([this, angle, path, radius, amp, wl] {
        const Clip* c = clip();
        if (!c)
            return;
        const TextStyle s = TextStyle::fromJson(c->content);
        const QSignalBlocker b1(angle), b2(path), b3(radius), b4(amp), b5(wl);
        angle->setValue(s.gradientAngle);
        path->setCurrentIndex(s.pathType);
        radius->setValue(s.pathRadius);
        amp->setValue(s.waveAmplitude);
        wl->setValue(s.waveLength);
        radius->setEnabled(s.pathType == 1);
        amp->setEnabled(s.pathType == 2);
        wl->setEnabled(s.pathType == 2);
    });
}

void ClipInspector::buildParticlesSection()
{
    auto* g = group(tr("Particles"), m_body);
    auto* f = formFor(g);
    // Preset
    auto* presetRow = new QHBoxLayout;
    auto* preset = new QComboBox(g);
    for (const ParticlePreset& p : particlePresets()) {
        preset->addItem(p.name, p.id);
        preset->setItemData(preset->count() - 1, p.description, Qt::ToolTipRole);
    }
    auto* apply = new QToolButton(g);
    apply->setText(tr("Apply"));
    apply->setToolTip(tr("Replace all particle settings with this preset"));
    presetRow->addWidget(preset, 1);
    presetRow->addWidget(apply);
    f->addRow(tr("Preset"), presetRow);
    connect(apply, &QToolButton::clicked, this, [this, preset] {
        if (!m_project)
            return;
        const QJsonObject json = particlePreset(preset->currentData().toString(), m_project->settings().width,
                                                m_project->settings().height).toJson();
        editContent(QStringLiteral("preset"), [&](QJsonObject& o) { o = json; }, false);
        refresh();
    });

    auto* shape = new QComboBox(g);
    for (int i = 0; i <= int(ParticleStyle::Shape::Ring); ++i)
        shape->addItem(ParticleStyle::shapeName(ParticleStyle::Shape(i)));
    auto* emitter = new QComboBox(g);
    for (int i = 0; i <= int(ParticleStyle::Emitter::Circle); ++i)
        emitter->addItem(ParticleStyle::emitterName(ParticleStyle::Emitter(i)));
    f->addRow(tr("Shape"), shape);
    f->addRow(tr("Emitter"), emitter);
    connect(shape, &QComboBox::activated, this, [this](int i) {
        editContent(QStringLiteral("shape"), [&](QJsonObject& o) { o[QStringLiteral("shape")] = i; }, false);
    });
    connect(emitter, &QComboBox::activated, this, [this](int i) {
        editContent(QStringLiteral("emitter"), [&](QJsonObject& o) { o[QStringLiteral("emitter")] = i; }, false);
    });

    struct Field { const char* key; QString label; double min, max, step; QString suffix; double scale; };
    const QVector<Field> fields = {
        {"emitterWidth", tr("Emitter width"), 0, 100000, 10, tr(" px"), 1},
        {"emitterHeight", tr("Emitter height"), 0, 100000, 10, tr(" px"), 1},
        {"originX", tr("Emitter X"), -100000, 100000, 1, tr(" px"), 1},
        {"originY", tr("Emitter Y"), -100000, 100000, 1, tr(" px"), 1},
        {"rate", tr("Particles / second"), 0, 2000, 1, QString(), 1},
        {"burst", tr("Burst at start"), 0, kMaxParticles, 10, QString(), 1},
        {"life", tr("Lifetime"), 0.05, 60, 0.1, tr(" s"), 1},
        {"speed", tr("Speed"), 0, 20000, 10, tr(" px/s"), 1},
        {"direction", tr("Direction"), -360, 360, 5, QStringLiteral("°"), 1},
        {"spread", tr("Spread"), 0, 360, 5, QStringLiteral("°"), 1},
        {"gravity", tr("Gravity"), -20000, 20000, 10, tr(" px/s²"), 1},
        {"drag", tr("Air resistance"), 0, 50, 0.1, QString(), 1},
        {"size", tr("Size"), 0.1, 2000, 1, tr(" px"), 1},
        {"sizeEnd", tr("Size at end"), 0, 2000, 5, QStringLiteral(" %"), 100},
        {"opacity", tr("Opacity at start"), 0, 100, 1, QStringLiteral(" %"), 1},
        {"opacityEnd", tr("Opacity at end"), 0, 100, 1, QStringLiteral(" %"), 1},
        {"spin", tr("Spin"), -36000, 36000, 10, tr("°/s"), 1},
        {"wobble", tr("Sway"), 0, 5000, 1, tr(" px"), 1},
    };
    QVector<std::pair<QDoubleSpinBox*, Field>> spins;
    for (const Field& fd : fields) {
        auto* s = new QDoubleSpinBox(g);
        s->setRange(fd.min, fd.max);
        s->setSingleStep(fd.step);
        s->setDecimals(fd.step < 1 ? 2 : 0);
        s->setSuffix(fd.suffix);
        s->setKeyboardTracking(false);
        f->addRow(fd.label, s);
        const QString key = QString::fromLatin1(fd.key);
        const double scale = fd.scale;
        connect(s, &QDoubleSpinBox::valueChanged, this, [this, key, scale](double v) {
            editContent(key, [&](QJsonObject& o) { o[key] = key == QLatin1String("burst") ? QJsonValue(int(v)) : QJsonValue(v / scale); });
        });
        spins.push_back({s, fd});
    }
    // Colours (up to 4; a cleared slot is skipped).
    auto* colourRow = new QHBoxLayout;
    QVector<QToolButton*> swatches;
    for (int i = 0; i < 4; ++i) {
        auto* b = new QToolButton(g);
        b->setFixedSize(34, 22);
        b->setToolTip(tr("Click to choose · right-click to remove"));
        b->setContextMenuPolicy(Qt::CustomContextMenu);
        colourRow->addWidget(b);
        swatches.push_back(b);
        auto setColour = [this, i](quint32 argb) {
            editContent(QStringLiteral("colors"), [&](QJsonObject& o) {
                QJsonArray a = o.value(QStringLiteral("colors")).toArray();
                while (a.size() <= i)
                    a.append(QStringLiteral("#00000000"));
                a[i] = colorToString(argb);
                QJsonArray cleaned;
                for (const QJsonValue& v : a)
                    if (colorFromString(v.toString(), 0) >> 24)
                        cleaned.append(v);
                if (cleaned.isEmpty())
                    cleaned.append(QStringLiteral("#ffffffff"));
                o[QStringLiteral("colors")] = cleaned;
            }, false);
            refresh();
        };
        connect(b, &QToolButton::clicked, this, [this, i, setColour] {
            const Clip* c = clip();
            const ParticleStyle s = c ? ParticleStyle::fromJson(c->content) : ParticleStyle();
            const QColor start = i < s.colors.size() ? QColor::fromRgba(s.colors[i]) : QColor(Qt::white);
            const QColor chosen = QColorDialog::getColor(start, this, tr("Particle Colour"), QColorDialog::ShowAlphaChannel);
            if (chosen.isValid())
                setColour(chosen.rgba());
        });
        connect(b, &QToolButton::customContextMenuRequested, this, [setColour] { setColour(0); });
    }
    colourRow->addStretch(1);
    f->addRow(tr("Colours"), colourRow);
    auto* additive = new QCheckBox(tr("Glow (add light)"), g);
    auto* prewarm = new QCheckBox(tr("Already full at the start"), g);
    auto* seed = new QSpinBox(g);
    seed->setRange(1, 999999);
    seed->setToolTip(tr("Change for a different random pattern"));
    f->addRow(QString(), additive);
    f->addRow(QString(), prewarm);
    f->addRow(tr("Random seed"), seed);
    connect(additive, &QCheckBox::toggled, this, [this](bool on) {
        editContent(QStringLiteral("additive"), [&](QJsonObject& o) { o[QStringLiteral("additive")] = on; }, false);
    });
    connect(prewarm, &QCheckBox::toggled, this, [this](bool on) {
        editContent(QStringLiteral("prewarm"), [&](QJsonObject& o) { o[QStringLiteral("prewarm")] = on; }, false);
    });
    connect(seed, &QSpinBox::valueChanged, this, [this](int v) {
        editContent(QStringLiteral("seed"), [&](QJsonObject& o) { o[QStringLiteral("seed")] = v; });
    });
    m_layout->addWidget(g);

    m_refreshers.push_back([this, preset, shape, emitter, spins, swatches, additive, prewarm, seed] {
        const Clip* c = clip();
        if (!c)
            return;
        const ParticleStyle s = ParticleStyle::fromJson(c->content);
        const QJsonObject json = s.toJson();
        {
            const QSignalBlocker b1(preset), b2(shape), b3(emitter), b4(additive), b5(prewarm), b6(seed);
            preset->setCurrentIndex(std::max(0, preset->findData(s.preset)));
            shape->setCurrentIndex(int(s.shape));
            emitter->setCurrentIndex(int(s.emitter));
            additive->setChecked(s.additive);
            prewarm->setChecked(s.prewarm);
            seed->setValue(s.seed);
        }
        for (const auto& [spin, fd] : spins) {
            const QSignalBlocker b(spin);
            spin->setValue(json.value(QString::fromLatin1(fd.key)).toDouble() * fd.scale);
        }
        for (int i = 0; i < swatches.size(); ++i) {
            const QColor col = i < s.colors.size() ? QColor::fromRgba(s.colors[i]) : QColor(0, 0, 0, 0);
            const QString css = col.alpha() ? QStringLiteral("QToolButton{background:%1; border:1px solid #555; border-radius:3px;}").arg(col.name())
                                            : QStringLiteral("QToolButton{background:transparent; border:1px dashed #555; border-radius:3px;}");
            if (swatches[i]->styleSheet() != css)
                swatches[i]->setStyleSheet(css);
            swatches[i]->setText(col.alpha() ? QString() : QStringLiteral("+"));
        }
    });
}

} // namespace mf
