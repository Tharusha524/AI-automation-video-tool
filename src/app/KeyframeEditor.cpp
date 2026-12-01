#include "KeyframeEditor.h"

#include "Project.h"
#include "TimelineCommands.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <cmath>

namespace mf {

namespace {
constexpr int kMargin = 36;
const QColor kCurve(0x4f, 0xc3, 0xf7);
const QColor kKey(0xff, 0xa7, 0x26);
} // namespace

// =============================================================== view
CurveView::CurveView(QWidget* parent) : QWidget(parent)
{
    setMinimumHeight(140);
    setMouseTracking(true);
}

const Clip* CurveView::clip() const
{
    return m_project ? m_project->timeline()->findClip(m_clipId) : nullptr;
}

const Property* CurveView::property() const
{
    const Clip* c = clip();
    if (!c)
        return nullptr;
    auto it = c->props.constFind(m_property);
    return it == c->props.constEnd() ? nullptr : &it.value();
}

void CurveView::setTarget(Project* project, const QString& clipId, const QString& prop)
{
    m_project = project;
    m_clipId = clipId;
    m_property = prop;
    m_selected = -1;
    m_rangeFrozen = false;
    computeRange();
    update();
    emit selectedKeyChanged(-1);
}

void CurveView::setPlayhead(Flicks t)
{
    m_playhead = t;
    update();
}

void CurveView::selectKey(int index)
{
    m_selected = index;
    update();
    emit selectedKeyChanged(index);
}

void CurveView::computeRange()
{
    const Clip* c = clip();
    if (!c)
        return;
    // Time: the clip's source range.
    m_t0 = std::min(c->sourceTime(c->start), c->sourceTime(c->end()));
    m_t1 = std::max(m_t0 + 1, std::max(c->sourceTime(c->start), c->sourceTime(c->end())));
    if (m_rangeFrozen)
        return; // keep the value scale stable while dragging
    // Value: min/max of the sampled curve with 10 % padding.
    double lo = 1e300, hi = -1e300;
    const Property* p = property();
    for (int i = 0; i <= 200; ++i) {
        const Flicks t = m_t0 + (m_t1 - m_t0) * i / 200;
        const double v = p ? p->valueAt(t) : prop::defaultValue(m_property);
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }
    if (p)
        for (const Keyframe& k : p->keys) {
            lo = std::min(lo, k.value);
            hi = std::max(hi, k.value);
        }
    if (hi - lo < 1e-6) {
        lo -= 1;
        hi += 1;
    }
    const double pad = (hi - lo) * 0.12;
    m_v0 = lo - pad;
    m_v1 = hi + pad;
}

QRectF CurveView::plotRect() const
{
    return QRectF(kMargin + 10, 10, width() - kMargin - 22, height() - 30);
}

QPointF CurveView::toScreen(Flicks t, double v) const
{
    const QRectF r = plotRect();
    const double x = r.left() + r.width() * double(t - m_t0) / double(m_t1 - m_t0);
    const double y = r.bottom() - r.height() * (v - m_v0) / (m_v1 - m_v0);
    return {x, y};
}

Flicks CurveView::timeAt(double x) const
{
    const QRectF r = plotRect();
    return m_t0 + Flicks((x - r.left()) / r.width() * double(m_t1 - m_t0));
}

double CurveView::valueAt(double y) const
{
    const QRectF r = plotRect();
    return m_v0 + (r.bottom() - y) / r.height() * (m_v1 - m_v0);
}

void CurveView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(0x17, 0x18, 0x1b));
    p.setRenderHint(QPainter::Antialiasing);
    const Clip* c = clip();
    if (!c || m_property.isEmpty()) {
        p.setPen(QColor(0x6c, 0x6f, 0x76));
        p.drawText(rect(), Qt::AlignCenter,
                   tr("Select a clip and an animated property.\nClick ◇ next to a property in the Inspector to animate it."));
        return;
    }
    if (!m_rangeFrozen)
        computeRange();
    const QRectF r = plotRect();

    // Grid + value labels
    p.setPen(QColor(0x2a, 0x2c, 0x31));
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.8);
    p.setFont(small);
    for (int i = 0; i <= 4; ++i) {
        const double v = m_v0 + (m_v1 - m_v0) * i / 4;
        const double y = toScreen(m_t0, v).y();
        p.setPen(QColor(0x2a, 0x2c, 0x31));
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
        p.setPen(QColor(0x6c, 0x6f, 0x76));
        p.drawText(QRectF(0, y - 8, kMargin + 6, 16), Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'f', 1));
    }
    // Time labels (seconds into the clip)
    const double secs = time::toSeconds(m_t1 - m_t0);
    const double step = secs > 20 ? 5 : secs > 8 ? 2 : secs > 3 ? 1 : 0.5;
    for (double s = 0; s <= secs + 1e-9; s += step) {
        const double x = toScreen(m_t0 + time::fromSeconds(s), m_v0).x();
        p.setPen(QColor(0x2a, 0x2c, 0x31));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        p.setPen(QColor(0x6c, 0x6f, 0x76));
        p.drawText(QRectF(x - 20, r.bottom() + 2, 40, 14), Qt::AlignCenter, QStringLiteral("%1s").arg(s));
    }

    const Property* prop = property();
    const Property fallback{prop::defaultValue(m_property), {}};
    const Property& pr = prop ? *prop : fallback;

    // Curve (sampled per pixel so any easing shape is exact)
    QPainterPath curve;
    for (int x = int(r.left()); x <= int(r.right()); ++x) {
        const Flicks t = timeAt(x);
        const QPointF pt = toScreen(t, pr.valueAt(t));
        x == int(r.left()) ? curve.moveTo(pt) : curve.lineTo(pt);
    }
    p.setPen(QPen(kCurve, 2));
    p.drawPath(curve);

    // Bezier handles of the selected key's outgoing segment
    if (m_selected >= 0 && m_selected + 1 < pr.keys.size() && pr.keys[m_selected].out.type == Easing::Type::Bezier) {
        const Keyframe& a = pr.keys[m_selected];
        const Keyframe& b = pr.keys[m_selected + 1];
        const Easing& e = a.out;
        auto seg = [&](double u, double w) {
            return toScreen(a.time + Flicks(u * double(b.time - a.time)), a.value + w * (b.value - a.value));
        };
        const QPointF p0 = toScreen(a.time, a.value), p3 = toScreen(b.time, b.value);
        const QPointF h1 = seg(e.x1, e.y1), h2 = seg(e.x2, e.y2);
        p.setPen(QPen(QColor(0xdc, 0xdd, 0xe0, 150), 1));
        p.drawLine(p0, h1);
        p.drawLine(p3, h2);
        p.setBrush(QColor(0xdc, 0xdd, 0xe0));
        p.drawEllipse(h1, 5, 5);
        p.drawEllipse(h2, 5, 5);
    }

    // Keyframes
    for (int i = 0; i < pr.keys.size(); ++i) {
        const QPointF pt = toScreen(pr.keys[i].time, pr.keys[i].value);
        QPolygonF d;
        d << pt + QPointF(0, -7) << pt + QPointF(7, 0) << pt + QPointF(0, 7) << pt + QPointF(-7, 0);
        p.setPen(QPen(i == m_selected ? Qt::white : QColor(0, 0, 0), 1.5));
        p.setBrush(i == m_selected ? QColor(Qt::white) : kKey);
        p.drawPolygon(d);
    }

    // Playhead
    const Flicks st = c->sourceTime(m_playhead);
    if (st >= m_t0 && st <= m_t1) {
        const double x = toScreen(st, 0).x();
        p.setPen(QPen(QColor(0xff, 0x4d, 0x4d), 1.5));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }
}

void CurveView::mousePressEvent(QMouseEvent* e)
{
    const Property* pr = property();
    const Clip* c = clip();
    if (!c)
        return;
    m_drag = Drag::None;
    m_rangeFrozen = true;
    if (pr) {
        // Handles first (they sit on top)
        if (m_selected >= 0 && m_selected + 1 < pr->keys.size() && pr->keys[m_selected].out.type == Easing::Type::Bezier) {
            const Keyframe& a = pr->keys[m_selected];
            const Keyframe& b = pr->keys[m_selected + 1];
            const Easing& ez = a.out;
            auto seg = [&](double u, double w) {
                return toScreen(a.time + Flicks(u * double(b.time - a.time)), a.value + w * (b.value - a.value));
            };
            if (QLineF(seg(ez.x1, ez.y1), e->position()).length() < 8) {
                m_drag = Drag::Handle1;
                return;
            }
            if (QLineF(seg(ez.x2, ez.y2), e->position()).length() < 8) {
                m_drag = Drag::Handle2;
                return;
            }
        }
        for (int i = 0; i < pr->keys.size(); ++i)
            if (QLineF(toScreen(pr->keys[i].time, pr->keys[i].value), e->position()).length() < 9) {
                selectKey(i);
                m_drag = Drag::Key;
                m_project->undoStack()->breakMerge();
                return;
            }
    }
    // Empty area: move the playhead there.
    selectKey(-1);
    m_drag = Drag::Playhead;
    emit seekRequested(c->timelineTime(timeAt(e->position().x())));
}

void CurveView::mouseMoveEvent(QMouseEvent* e)
{
    const Clip* c = clip();
    const Property* pr = property();
    if (!c || m_drag == Drag::None)
        return;
    if (m_drag == Drag::Playhead) {
        emit seekRequested(c->timelineTime(timeAt(e->position().x())));
        return;
    }
    if (!pr || m_selected < 0 || m_selected >= pr->keys.size())
        return;
    if (m_drag == Drag::Key) {
        const Keyframe& k = pr->keys[m_selected];
        Flicks t = (e->modifiers() & Qt::ShiftModifier) ? k.time : timeAt(e->position().x());
        const Flicks fd = time::frameDuration(m_project->settings().frameRate);
        t = Flicks(std::llround(double(t) / double(fd))) * fd; // keys on the frame grid
        timeline_ops::moveKey(*m_project, m_clipId, m_property, m_selected, t, valueAt(e->position().y()));
        return;
    }
    // Bezier handle: convert to normalised segment coordinates.
    if (m_selected + 1 >= pr->keys.size())
        return;
    const Keyframe& a = pr->keys[m_selected];
    const Keyframe& b = pr->keys[m_selected + 1];
    const double u = std::clamp(double(timeAt(e->position().x()) - a.time) / double(b.time - a.time), 0.0, 1.0);
    const double dv = b.value - a.value;
    const double w = std::abs(dv) < 1e-9 ? 0.0 : (valueAt(e->position().y()) - a.value) / dv;
    Easing ez = a.out;
    if (m_drag == Drag::Handle1) {
        ez.x1 = u;
        ez.y1 = std::clamp(w, -2.0, 3.0);
    } else {
        ez.x2 = u;
        ez.y2 = std::clamp(w, -2.0, 3.0);
    }
    timeline_ops::updateClip(
        *m_project, m_clipId,
        [&](Clip& cl) {
            auto it = cl.props.find(m_property);
            if (it != cl.props.end() && m_selected < it->keys.size())
                it->keys[m_selected].out = ez;
        },
        tr("Adjust Easing"), QStringLiteral("ease/") + m_clipId + m_property + QString::number(m_selected));
}

void CurveView::mouseReleaseEvent(QMouseEvent*)
{
    m_drag = Drag::None;
    m_rangeFrozen = false;
    if (m_project)
        m_project->undoStack()->breakMerge();
    update();
}

// ============================================================= editor
KeyframeEditor::KeyframeEditor(QWidget* parent) : QWidget(parent)
{
    m_property = new QComboBox(this);
    m_property->setMinimumWidth(160);
    m_curve = new CurveView(this);
    m_info = new QLabel(this);
    m_info->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    // Changing hint text must never resize the dock (buttons would jump).
    m_info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_info->setMinimumWidth(40);

    m_presets = new QWidget(this);
    auto* pl = new QHBoxLayout(m_presets);
    pl->setContentsMargins(0, 0, 0, 0);
    pl->setSpacing(2);
    const QList<std::pair<QString, Easing>> presets = {
        {tr("Linear"), Easing::linear()},     {tr("Ease In"), Easing::easeIn()},
        {tr("Ease Out"), Easing::easeOut()},  {tr("Ease In-Out"), Easing::easeInOut()},
        {tr("Back"), Easing::backOut()},      {tr("Hold"), Easing::hold()},
    };
    for (const auto& [name, e] : presets) {
        auto* b = new QPushButton(name, m_presets);
        b->setToolTip(tr("Easing from the selected keyframe to the next one"));
        connect(b, &QPushButton::clicked, this, [this, e = e] { applyEasing(e); });
        pl->addWidget(b);
    }

    auto* top = new QHBoxLayout;
    top->setContentsMargins(6, 4, 6, 2);
    top->addWidget(new QLabel(tr("Property"), this));
    top->addWidget(m_property);
    top->addSpacing(12);
    top->addWidget(m_presets);
    top->addStretch(1);
    top->addWidget(m_info);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top);
    layout->addWidget(m_curve, 1);

    connect(m_property, &QComboBox::activated, this,
            [this] { m_curve->setTarget(m_project, m_clipId, m_property->currentData().toString()); });
    connect(m_curve, &CurveView::seekRequested, this, &KeyframeEditor::seekRequested);
    connect(m_curve, &CurveView::selectedKeyChanged, this, [this](int i) {
        m_presets->setEnabled(i >= 0);
        m_info->setText(i >= 0 ? tr("Keyframe %1 selected · drag to move (Shift = value only)").arg(i + 1)
                               : tr("Click a keyframe to edit its easing"));
    });
    m_presets->setEnabled(false);
}

void KeyframeEditor::setClip(Project* project, const QString& clipId)
{
    if (m_project && m_project != project)
        disconnect(m_project->timeline(), nullptr, this, nullptr);
    if (project && project != m_project)
        connect(project->timeline(), &Timeline::changed, this, [this] {
            refreshProperties();
            m_curve->update();
        });
    m_project = project;
    m_clipId = clipId;
    refreshProperties();
    m_curve->setTarget(project, clipId, m_property->currentData().toString());
}

void KeyframeEditor::setPlayhead(Flicks t)
{
    m_curve->setPlayhead(t);
}

void KeyframeEditor::refreshProperties()
{
    const Clip* c = m_project ? m_project->timeline()->findClip(m_clipId) : nullptr;
    const QString current = m_property->currentData().toString();
    const QSignalBlocker block(m_property);
    m_property->clear();
    if (!c) {
        m_curve->setTarget(nullptr, {}, {});
        return;
    }
    for (auto it = c->props.cbegin(); it != c->props.cend(); ++it)
        if (it->animated())
            m_property->addItem(prop::displayName(it.key()) + tr("  (%n keys)", nullptr, int(it->keys.size())), it.key());
    if (m_property->count() == 0) {
        m_property->addItem(tr("(no animated properties)"), QString());
        m_property->setEnabled(false);
    } else {
        m_property->setEnabled(true);
    }
    const int idx = m_property->findData(current);
    m_property->setCurrentIndex(std::max(0, idx));
    if (idx < 0)
        m_curve->setTarget(m_project, m_clipId, m_property->currentData().toString());
}

void KeyframeEditor::applyEasing(const Easing& e)
{
    const int key = m_curve->selectedKey();
    const QString prop = m_property->currentData().toString();
    if (!m_project || key < 0 || prop.isEmpty())
        return;
    timeline_ops::setKeyEasing(*m_project, m_clipId, prop, key, e);
}

} // namespace mf
