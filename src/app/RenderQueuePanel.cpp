#include "RenderQueuePanel.h"

#include "RenderQueue.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace mf {

RenderQueuePanel::RenderQueuePanel(RenderQueue* queue, QWidget* parent) : QWidget(parent), m_queue(queue)
{
    m_list = new QTreeWidget(this);
    m_list->setColumnCount(4);
    m_list->setHeaderLabels({tr("Video"), tr("Format"), tr("Progress"), tr("Status")});
    m_list->setRootIsDecorated(false);
    m_list->setUniformRowHeights(true);
    m_list->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_list->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    m_list->setColumnWidth(0, 200);
    m_list->setColumnWidth(1, 150);
    m_list->setColumnWidth(2, 140);
    m_empty = new QLabel(tr("No exports yet. Use File → Export Video (Ctrl+M)."), this);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setStyleSheet(QStringLiteral("color:#7c7f86;"));

    m_cancel = new QPushButton(tr("Cancel"), this);
    m_remove = new QPushButton(tr("Remove"), this);
    m_clear = new QPushButton(tr("Clear Finished"), this);
    m_folder = new QPushButton(tr("Open Folder"), this);
    m_play = new QPushButton(tr("Play"), this);
    auto* buttons = new QHBoxLayout;
    for (QPushButton* b : {m_cancel, m_remove, m_clear})
        buttons->addWidget(b);
    buttons->addStretch(1);
    buttons->addWidget(m_folder);
    buttons->addWidget(m_play);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_empty, 1);
    layout->addLayout(buttons);

    connect(m_queue, &RenderQueue::jobAdded, this, &RenderQueuePanel::addRow);
    connect(m_queue, &RenderQueue::jobChanged, this, &RenderQueuePanel::updateRow);
    connect(m_queue, &RenderQueue::jobRemoved, this, &RenderQueuePanel::removeRow);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &RenderQueuePanel::updateButtons);
    connect(m_cancel, &QPushButton::clicked, this, [this] { m_queue->cancel(selectedId()); });
    connect(m_remove, &QPushButton::clicked, this, [this] { m_queue->remove(selectedId()); });
    connect(m_clear, &QPushButton::clicked, this, [this] { m_queue->clearFinished(); });
    connect(m_folder, &QPushButton::clicked, this, [this] {
        const RenderQueue::Job* j = m_queue->job(selectedId());
        if (!j)
            return;
        const QString path = j->result.ok ? j->result.path : j->settings.outputPath;
        if (QFileInfo::exists(path))
            QProcess::startDetached(QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), QDir::toNativeSeparators(path)});
        else
            QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    });
    connect(m_play, &QPushButton::clicked, this, [this] {
        if (const RenderQueue::Job* j = m_queue->job(selectedId()); j && j->result.ok)
            QDesktopServices::openUrl(QUrl::fromLocalFile(j->result.path)); // the system's default player
    });
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this] { m_play->click(); });

    for (const RenderQueue::Job& j : m_queue->jobs())
        addRow(j.id);
    updateButtons();
}

int RenderQueuePanel::selectedId() const
{
    const QList<QTreeWidgetItem*> sel = m_list->selectedItems();
    return sel.isEmpty() ? -1 : sel.first()->data(0, Qt::UserRole).toInt();
}

void RenderQueuePanel::addRow(int id)
{
    const RenderQueue::Job* j = m_queue->job(id);
    if (!j)
        return;
    auto* item = new QTreeWidgetItem(m_list);
    item->setData(0, Qt::UserRole, id);
    item->setText(0, j->name);
    item->setToolTip(0, QDir::toNativeSeparators(j->settings.outputPath));
    const QSize size = j->ctx ? exportSize(*j->ctx, j->settings) : QSize();
    item->setText(1, QStringLiteral("%1 · %2p").arg(codecDisplayName(j->settings.codec)).arg(std::min(size.width(), size.height())));
    auto* bar = new QProgressBar(m_list);
    bar->setRange(0, 1000);
    bar->setTextVisible(true);
    bar->setMaximumHeight(16);
    m_list->setItemWidget(item, 2, bar);
    m_items[id] = item;
    m_bars[id] = bar;
    updateRow(id);
    m_list->setCurrentItem(item);
}

void RenderQueuePanel::updateRow(int id)
{
    const RenderQueue::Job* j = m_queue->job(id);
    QTreeWidgetItem* item = m_items.value(id);
    if (!j || !item)
        return;
    const QString status = RenderQueue::statusText(*j);
    item->setText(3, status);
    item->setToolTip(3, j->result.warnings.isEmpty() ? status : status + QStringLiteral("\n\n") + j->result.warnings.join('\n'));
    QColor colour = QColor(0xc3, 0xc5, 0xca);
    if (j->status == RenderQueue::Status::Done)
        colour = j->result.warnings.isEmpty() ? QColor(0x81, 0xc7, 0x84) : QColor(0xff, 0xd5, 0x4f);
    else if (j->status == RenderQueue::Status::Failed)
        colour = QColor(0xff, 0x8a, 0x65);
    item->setForeground(3, colour);
    QProgressBar* bar = m_bars.value(id);
    const int total = std::max(1, j->progress.totalFrames);
    bar->setValue(j->status == RenderQueue::Status::Done ? 1000 : 1000 * j->progress.frame / total);
    bar->setFormat(j->status == RenderQueue::Status::Done ? tr("100%") : QStringLiteral("%p%"));
    updateButtons();
}

void RenderQueuePanel::removeRow(int id)
{
    delete m_items.take(id); // also deletes its item widget
    m_bars.remove(id);
    updateButtons();
}

void RenderQueuePanel::updateButtons()
{
    const bool any = !m_items.isEmpty();
    m_list->setVisible(any);
    m_empty->setVisible(!any);
    const RenderQueue::Job* j = m_queue->job(selectedId());
    const bool active = j && (j->status == RenderQueue::Status::Queued || j->status == RenderQueue::Status::Testing ||
                              j->status == RenderQueue::Status::Rendering);
    m_cancel->setEnabled(active);
    m_remove->setEnabled(j && j->id != -1 && !(active && j->status != RenderQueue::Status::Queued));
    m_clear->setEnabled(any);
    m_folder->setEnabled(j != nullptr);
    m_play->setEnabled(j && j->status == RenderQueue::Status::Done);
}

} // namespace mf
