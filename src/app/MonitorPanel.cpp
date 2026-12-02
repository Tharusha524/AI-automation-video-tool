#include "MonitorPanel.h"

#include "PlaybackEngine.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace mf {

FrameView::FrameView(QWidget* parent) : QWidget(parent)
{
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(320, 180);
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
}

QRectF FrameView::frameRect() const
{
    const QSizeF src = m_frame.isNull() ? QSizeF(m_canvas) : QSizeF(m_frame.size());
    const QSizeF s = src.scaled(QSizeF(size() - QSize(16, 16)), Qt::KeepAspectRatio);
    return QRectF((width() - s.width()) / 2, (height() - s.height()) / 2, s.width(), s.height());
}

QTransform FrameView::canvasToView() const
{
    const QRectF r = frameRect();
    if (m_canvas.isEmpty())
        return {};
    return QTransform::fromScale(r.width() / m_canvas.width(), r.height() / m_canvas.height()) *
           QTransform::fromTranslate(r.left(), r.top());
}

QPolygonF FrameView::selectionPolygon() const
{
    return (m_sel.world * canvasToView()).map(QPolygonF(m_sel.rect));
}

QPointF FrameView::rotateHandle() const
{
    const QPolygonF poly = selectionPolygon();
    if (poly.size() < 4)
        return {};
    const QPointF topMid = (poly[0] + poly[1]) / 2;
    const QPointF centre = (poly[0] + poly[2]) / 2;
    QLineF dir(centre, topMid);
    if (dir.length() < 1e-6)
        return topMid;
    dir.setLength(dir.length() + 28);
    return dir.p2();
}

void FrameView::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(0x0b, 0x0b, 0x0c));
    if (!m_frame.isNull()) {
        const QRectF target = frameRect();
        // Smooth scaling only when shrinking a lot; nearest is faster and sharp enough otherwise.
        p.setRenderHint(QPainter::SmoothPixmapTransform, target.width() < m_frame.width() / 2);
        p.drawImage(target, m_frame);
    }
    if (!m_message.isEmpty()) {
        p.setPen(QColor(0x7c, 0x7f, 0x86));
        p.drawText(rect(), Qt::AlignCenter, m_message);
    }
    if (m_overlay && m_sel.valid) {
        p.setRenderHint(QPainter::Antialiasing);
        const QPolygonF poly = selectionPolygon();
        p.setPen(QPen(QColor(0x3d, 0x8b, 0xfd), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(poly);
        p.setBrush(Qt::white);
        p.setPen(QPen(QColor(0x3d, 0x8b, 0xfd), 1.5));
        for (int i = 0; i < 4 && i < poly.size(); ++i)
            p.drawRect(QRectF(poly[i] - QPointF(4.5, 4.5), QSizeF(9, 9)));
        const QPointF rh = rotateHandle();
        p.drawLine((poly[0] + poly[1]) / 2, rh);
        p.drawEllipse(rh, 6, 6);
        // Anchor point
        const QPointF a = canvasToView().map(m_sel.anchor);
        p.setPen(QPen(QColor(0xff, 0xd5, 0x4f), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(a, 5, 5);
        p.drawLine(a - QPointF(9, 0), a + QPointF(9, 0));
        p.drawLine(a - QPointF(0, 9), a + QPointF(0, 9));
    }
    if (m_overlay && !m_edit.isEmpty()) {
        p.setRenderHint(QPainter::Antialiasing);
        const QTransform cv = canvasToView();
        const QColor accent(0xff, 0x8a, 0x3d);
        p.setBrush(Qt::NoBrush);
        for (const QPolygonF& poly : m_edit.paths) {
            p.setPen(QPen(QColor(0, 0, 0, 140), 3));
            p.drawPolyline(cv.map(poly));
            p.setPen(QPen(accent, 1.5, Qt::DashLine));
            p.drawPolyline(cv.map(poly));
        }
        for (const EditHandle& h : m_edit.handles) {
            const QPointF v = cv.map(h.pos);
            switch (h.kind) {
            case EditHandle::Kind::Tangent:
                p.setPen(QPen(accent, 1));
                p.drawLine(cv.map(h.lineFrom), v);
                p.setBrush(accent);
                p.drawEllipse(v, 3.5, 3.5);
                p.setBrush(Qt::NoBrush);
                break;
            case EditHandle::Kind::Key:
                p.setPen(QPen(accent, 1.5));
                p.setBrush(Qt::white);
                p.drawRect(QRectF(v - QPointF(4.5, 4.5), QSizeF(9, 9)));
                p.setBrush(Qt::NoBrush);
                break;
            case EditHandle::Kind::Point:
                p.setPen(QPen(accent, 1.5));
                p.setBrush(QColor(0x20, 0x20, 0x24));
                p.drawRect(QRectF(v - QPointF(4, 4), QSizeF(8, 8)));
                p.setBrush(Qt::NoBrush);
                break;
            }
        }
    }
    if (m_pen) {
        p.setPen(QColor(0xff, 0x8a, 0x3d));
        p.drawText(rect().adjusted(10, 8, -10, -8), Qt::AlignTop | Qt::AlignLeft,
                   tr("Pen: click to add points, drag for curves. Click the first point or press Enter to finish."));
    }
}

void FrameView::setPenMode(bool on)
{
    m_pen = on;
    m_penDown = false;
    if (on) {
        setCursor(Qt::CrossCursor);
        setFocus();
    } else {
        unsetCursor();
    }
    update();
}

int FrameView::handleAt(QPointF v) const
{
    if (!m_overlay)
        return -1;
    const QTransform cv = canvasToView();
    int best = -1;
    double bestD = 9.0;
    // Last drawn = on top: tangents are listed after their keys, so they win ties.
    for (const EditHandle& h : m_edit.handles) {
        const double d = QLineF(cv.map(h.pos), v).length();
        if (d <= bestD) {
            bestD = d;
            best = h.id;
        }
    }
    return best;
}

void FrameView::keyPressEvent(QKeyEvent* e)
{
    if (m_pen && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Escape)) {
        emit penFinished();
        return;
    }
    QWidget::keyPressEvent(e);
}

void FrameView::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton)
        return;
    setFocus();
    const QPointF v = e->position();
    const QPointF canvas = canvasToView().inverted().map(v);
    m_drag = -1;
    m_dragHandle = -1;
    if (m_pen) {
        m_penDown = true;
        emit penInput(canvas, 0);
        return;
    }
    m_dragHandle = handleAt(v);
    if (m_dragHandle >= 0) {
        emit handleDragged(m_dragHandle, canvas, false, e->modifiers() & Qt::AltModifier);
        return;
    }
    if (m_overlay && m_sel.valid) {
        const QPolygonF poly = selectionPolygon();
        if (QLineF(rotateHandle(), v).length() < 10)
            m_drag = int(DragMode::Rotate);
        for (int i = 0; i < 4 && m_drag < 0 && i < poly.size(); ++i)
            if (QLineF(poly[i], v).length() < 10)
                m_drag = int(DragMode::Scale);
        if (m_drag < 0 && poly.containsPoint(v, Qt::OddEvenFill))
            m_drag = int(DragMode::Move);
    }
    if (m_drag < 0) {
        emit layerPicked(canvas);
        // Clicking a layer selects it and lets you drag it straight away.
        if (m_sel.valid && selectionPolygon().containsPoint(v, Qt::OddEvenFill))
            m_drag = int(DragMode::Move);
    }
    m_dragStart = canvas;
}

void FrameView::mouseMoveEvent(QMouseEvent* e)
{
    if (m_pen) {
        if (m_penDown && (e->buttons() & Qt::LeftButton))
            emit penInput(canvasToView().inverted().map(e->position()), 1);
        return;
    }
    if (m_dragHandle >= 0 && (e->buttons() & Qt::LeftButton)) {
        emit handleDragged(m_dragHandle, canvasToView().inverted().map(e->position()), false,
                           e->modifiers() & Qt::AltModifier);
        return;
    }
    if (handleAt(e->position()) >= 0) {
        setCursor(Qt::PointingHandCursor);
        return;
    }
    if (m_drag >= 0 && (e->buttons() & Qt::LeftButton)) {
        emit transformDrag(m_drag, m_dragStart, canvasToView().inverted().map(e->position()), false);
        return;
    }
    if (!m_overlay || !m_sel.valid) {
        unsetCursor();
        return;
    }
    const QPointF v = e->position();
    const QPolygonF poly = selectionPolygon();
    if (QLineF(rotateHandle(), v).length() < 10)
        setCursor(Qt::CrossCursor);
    else if (std::any_of(poly.begin(), poly.end(), [&](const QPointF& c) { return QLineF(c, v).length() < 10; }))
        setCursor(Qt::SizeFDiagCursor);
    else if (poly.containsPoint(v, Qt::OddEvenFill))
        setCursor(Qt::SizeAllCursor);
    else
        unsetCursor();
}

void FrameView::mouseReleaseEvent(QMouseEvent* e)
{
    if (m_pen) {
        if (m_penDown)
            emit penInput(canvasToView().inverted().map(e->position()), 2);
        m_penDown = false;
        return;
    }
    if (m_dragHandle >= 0) {
        emit handleDragged(m_dragHandle, canvasToView().inverted().map(e->position()), true,
                           e->modifiers() & Qt::AltModifier);
        m_dragHandle = -1;
        return;
    }
    if (m_drag >= 0)
        emit transformDrag(m_drag, m_dragStart, canvasToView().inverted().map(e->position()), true);
    m_drag = -1;
}

namespace {
enum class Glyph { ToStart, Back, Play, Pause, Forward, ToEnd };

// Simple vector icons (consistent on every Windows version, unlike emoji).
QIcon transportIcon(Glyph g)
{
    const int sz = 32;
    QPixmap pm(sz, sz);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0xdc, 0xdd, 0xe0));
    auto tri = [&](double x0, double x1, bool right) {
        QPainterPath path;
        if (right) {
            path.moveTo(x0, 8);
            path.lineTo(x1, 16);
            path.lineTo(x0, 24);
        } else {
            path.moveTo(x1, 8);
            path.lineTo(x0, 16);
            path.lineTo(x1, 24);
        }
        path.closeSubpath();
        p.drawPath(path);
    };
    switch (g) {
    case Glyph::Play: tri(10, 24, true); break;
    case Glyph::Pause:
        p.drawRect(QRectF(10, 8, 4, 16));
        p.drawRect(QRectF(18, 8, 4, 16));
        break;
    case Glyph::Back:
        p.drawRect(QRectF(9, 9, 3, 14));
        tri(13, 23, false);
        break;
    case Glyph::Forward:
        tri(9, 19, true);
        p.drawRect(QRectF(20, 9, 3, 14));
        break;
    case Glyph::ToStart:
        p.drawRect(QRectF(6, 9, 3, 14));
        tri(9, 17, false);
        tri(17, 25, false);
        break;
    case Glyph::ToEnd:
        tri(7, 15, true);
        tri(15, 23, true);
        p.drawRect(QRectF(23, 9, 3, 14));
        break;
    }
    return QIcon(pm);
}
} // namespace

MonitorPanel::MonitorPanel(PlaybackEngine* engine, QWidget* parent) : QWidget(parent), m_engine(engine)
{
    m_view = new FrameView(this);

    auto button = [this](Glyph g, const QString& tip) {
        auto* b = new QToolButton(this);
        b->setIcon(transportIcon(g));
        b->setIconSize(QSize(22, 22));
        b->setToolTip(tip);
        b->setAutoRaise(true);
        b->setMinimumSize(34, 30);
        return b;
    };
    auto* toStart = button(Glyph::ToStart, tr("Go to start (Home)"));
    auto* back = button(Glyph::Back, tr("Previous frame (Left)"));
    m_play = button(Glyph::Play, tr("Play / Pause (Space)"));
    auto* fwd = button(Glyph::Forward, tr("Next frame (Right)"));
    auto* toEnd = button(Glyph::ToEnd, tr("Go to end (End)"));

    m_time = new QLabel(this);
    m_time->setStyleSheet(QStringLiteral("font-family:Consolas; font-size:13px; color:#e8e9ec; padding:0 10px;"));

    m_quality = new QComboBox(this);
    m_quality->addItem(tr("Full"), 1.0);
    m_quality->addItem(tr("1/2"), 0.5);
    m_quality->addItem(tr("1/4"), 0.25);
    m_quality->setToolTip(tr("Preview resolution. Lower is smoother on this PC; export is always full quality."));
    m_proxies = new QCheckBox(tr("Proxies"), this);
    m_proxies->setChecked(true);
    m_proxies->setToolTip(tr("Use 540p proxy files (when created) for smoother playback of heavy footage."));
    m_stats = new QLabel(this);
    m_stats->setStyleSheet(QStringLiteral("color:#6c6f76;"));

    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(8, 4, 8, 4);
    bar->addWidget(m_time);
    bar->addStretch(1);
    for (auto* b : {toStart, back, m_play, fwd, toEnd})
        bar->addWidget(b);
    bar->addStretch(1);
    bar->addWidget(m_stats);
    bar->addSpacing(8);
    bar->addWidget(new QLabel(tr("Preview"), this));
    bar->addWidget(m_quality);
    bar->addWidget(m_proxies);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(m_view, 1);
    auto* barHost = new QWidget(this);
    barHost->setLayout(bar);
    barHost->setStyleSheet(QStringLiteral("background:#18191b;"));
    layout->addWidget(barHost);

    connect(toStart, &QToolButton::clicked, engine, [engine] { engine->seek(0); });
    connect(toEnd, &QToolButton::clicked, engine, [engine] { engine->seek(engine->duration()); });
    connect(back, &QToolButton::clicked, engine, [engine] { engine->stepFrames(-1); });
    connect(fwd, &QToolButton::clicked, engine, [engine] { engine->stepFrames(1); });
    connect(m_play, &QToolButton::clicked, engine, &PlaybackEngine::togglePlay);
    connect(engine, &PlaybackEngine::frameReady, this, [this](const QImage& img, qint64) { m_view->setFrame(img); });
    connect(engine, &PlaybackEngine::positionChanged, this, &MonitorPanel::updateTime);
    connect(engine, &PlaybackEngine::playingChanged, this, [this](bool playing) {
        m_play->setIcon(transportIcon(playing ? Glyph::Pause : Glyph::Play));
    });
    connect(m_quality, &QComboBox::currentIndexChanged, this,
            [this] { emit previewScaleChanged(m_quality->currentData().toDouble()); });
    connect(m_proxies, &QCheckBox::toggled, this, &MonitorPanel::useProxiesChanged);

    auto* statsTimer = new QTimer(this);
    connect(statsTimer, &QTimer::timeout, this, &MonitorPanel::updateStats);
    statsTimer->start(500);
    updateTime(0);
}

void MonitorPanel::setPreviewScale(double scale)
{
    const int i = m_quality->findData(scale);
    if (i >= 0 && i != m_quality->currentIndex()) {
        const QSignalBlocker block(m_quality);
        m_quality->setCurrentIndex(i);
    }
}

bool MonitorPanel::useProxies() const
{
    return m_proxies->isChecked();
}

void MonitorPanel::setTimelineEmpty(bool empty)
{
    m_empty = empty;
    m_view->setMessage(empty ? tr("The timeline is empty.\nDrag media from the Media Library onto the timeline below.")
                             : QString());
    if (empty)
        m_view->setFrame({});
}

void MonitorPanel::updateTime(Flicks t)
{
    const Rational fps = m_engine->context() ? m_engine->context()->fps : Rational{30, 1};
    m_time->setText(QStringLiteral("%1 / %2").arg(time::toTimecode(t, fps), time::toTimecode(m_engine->duration(), fps)));
}

void MonitorPanel::updateStats()
{
    if (!m_engine->isPlaying()) {
        m_stats->clear();
        return;
    }
    const auto s = m_engine->stats();
    QString text = tr("dropped %1").arg(s.droppedFrames);
    if (!s.audioActive)
        text += tr(" · no audio device");
    m_stats->setText(text);
}

} // namespace mf
