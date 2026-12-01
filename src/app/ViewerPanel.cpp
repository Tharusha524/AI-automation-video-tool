#include "ViewerPanel.h"

#include "Thumbnailer.h"

#include <QPainter>
#include <QtConcurrent/QtConcurrentRun>

namespace mf {

ViewerPanel::ViewerPanel(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(320, 180);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

ViewerPanel::~ViewerPanel() = default;

void ViewerPanel::showMedia(const MediaItem* item)
{
    const quint64 gen = ++m_generation;
    m_image = {};
    m_error.clear();
    if (!item) {
        m_title.clear();
        m_subtitle.clear();
        update();
        return;
    }
    m_title = item->displayName();
    m_subtitle = mediaTypeName(item->type);
    if (item->info.width > 0)
        m_subtitle += QStringLiteral("  ·  %1×%2").arg(item->info.width).arg(item->info.height);
    if (item->missing) {
        m_error = tr("File is missing");
        update();
        return;
    }

    // Decode at roughly preview resolution on a worker thread (never the UI thread).
    const MediaItem copy = *item;
    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this, [this, watcher, gen] {
        watcher->deleteLater();
        if (gen != m_generation)
            return; // a newer selection replaced this one
        m_image = watcher->result();
        if (m_image.isNull())
            m_error = tr("Could not decode a preview frame");
        update();
        emit previewReady();
    });
    watcher->setFuture(QtConcurrent::run([copy] { return makePreviewImage(copy, QSize(1280, 720)); }));
    update();
}

void ViewerPanel::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    p.fillRect(rect(), QColor(0x0e, 0x0f, 0x10));
    p.setRenderHint(QPainter::SmoothPixmapTransform);

    const QRect area = rect().adjusted(16, 16, -16, -40);
    if (!m_image.isNull()) {
        const QSize s = m_image.size().scaled(area.size(), Qt::KeepAspectRatio);
        const QRect target(area.center().x() - s.width() / 2, area.center().y() - s.height() / 2, s.width(), s.height());
        p.drawImage(target, m_image);
    } else {
        p.setPen(QColor(0x5c, 0x5f, 0x66));
        QString msg;
        if (!m_error.isEmpty())
            msg = m_error;
        else if (!m_title.isEmpty())
            msg = tr("Loading preview…");
        else
            msg = tr("Select media to preview it here");
        p.drawText(area, Qt::AlignCenter, msg);
    }

    // Caption bar
    const QRect bar(0, height() - 32, width(), 32);
    p.fillRect(bar, QColor(0x18, 0x19, 0x1b));
    if (!m_title.isEmpty()) {
        p.setPen(QColor(0xdc, 0xdd, 0xe0));
        p.drawText(bar.adjusted(12, 0, -12, 0), Qt::AlignLeft | Qt::AlignVCenter,
                   fontMetrics().elidedText(m_title, Qt::ElideMiddle, bar.width() / 2));
        p.setPen(QColor(0x8b, 0x8e, 0x95));
        p.drawText(bar.adjusted(12, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter,
                   m_subtitle + tr("  ·  still preview"));
    }
}

} // namespace mf
