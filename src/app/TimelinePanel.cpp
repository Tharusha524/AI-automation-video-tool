#include "TimelinePanel.h"

#include "Project.h"
#include "TimelineWidget.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QScrollBar>
#include <QToolButton>
#include <QVBoxLayout>

namespace mf {

namespace {
QToolButton* toolButton(const QString& text, const QString& tip, QWidget* parent)
{
    auto* b = new QToolButton(parent);
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setMinimumWidth(28);
    return b;
}
} // namespace

TimelinePanel::TimelinePanel(ThumbnailCache* thumbs, WaveformCache* waves, QWidget* parent) : QWidget(parent)
{
    m_timeline = new TimelineWidget(thumbs, waves, this);
    m_hscroll = new QScrollBar(Qt::Horizontal, this);

    m_snap = toolButton(tr("Snap"), tr("Snap to clip edges and the playhead (N)"), this);
    m_snap->setCheckable(true);
    m_snap->setChecked(true);
    auto* zoomOut = toolButton(QStringLiteral("−"), tr("Zoom out (-)"), this);
    auto* zoomIn = toolButton(QStringLiteral("+"), tr("Zoom in (=)"), this);
    auto* fit = toolButton(tr("Fit"), tr("Fit the whole timeline in view (Shift+Z)"), this);
    m_info = new QLabel(this);
    m_info->setStyleSheet(QStringLiteral("color:#7c7f86;"));
    auto* help = new QLabel(tr("S split · Del delete · Space play"), this);
    help->setToolTip(tr("Drag media from the library onto a track · drag clip edges to trim (hold Ctrl to ripple) · "
                        "S split at playhead · Del delete · Shift+Del ripple delete · Space play/pause · "
                        "Ctrl+wheel zoom"));
    help->setStyleSheet(QStringLiteral("color:#5c5f66;"));

    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(6, 2, 6, 2);
    bar->setSpacing(2);
    bar->addWidget(m_snap);
    bar->addSpacing(8);
    bar->addWidget(zoomOut);
    bar->addWidget(zoomIn);
    bar->addWidget(fit);
    bar->addSpacing(12);
    bar->addWidget(m_info);
    bar->addStretch(1);
    bar->addWidget(help);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(bar);
    layout->addWidget(m_timeline, 1);
    layout->addWidget(m_hscroll);

    connect(m_snap, &QToolButton::toggled, m_timeline, &TimelineWidget::setSnapping);
    connect(zoomIn, &QToolButton::clicked, m_timeline, &TimelineWidget::zoomIn);
    connect(zoomOut, &QToolButton::clicked, m_timeline, &TimelineWidget::zoomOut);
    connect(fit, &QToolButton::clicked, m_timeline, &TimelineWidget::zoomToFit);
    connect(m_timeline, &TimelineWidget::viewChanged, this, &TimelinePanel::syncScrollbar);
    connect(m_hscroll, &QScrollBar::valueChanged, this, [this](int v) {
        if (!m_syncing)
            m_timeline->setScrollTime(Flicks(v) * (kFlicksPerSecond / 100)); // scrollbar unit = 10 ms
    });
}

void TimelinePanel::setProject(Project* project)
{
    m_timeline->setProject(project);
}

void TimelinePanel::syncScrollbar()
{
    m_syncing = true;
    const Flicks unit = kFlicksPerSecond / 100;
    const Flicks visible = m_timeline->visibleDuration();
    m_hscroll->setRange(0, int(std::max<Flicks>(0, m_timeline->contentDuration() - visible) / unit));
    m_hscroll->setPageStep(int(visible / unit));
    m_hscroll->setSingleStep(std::max(1, int(visible / unit / 20)));
    m_hscroll->setValue(int(m_timeline->scrollTime() / unit));
    m_syncing = false;
    m_info->setText(tr("Zoom %1 px/s").arg(int(m_timeline->pixelsPerSecond())));
}

} // namespace mf
