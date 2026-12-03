#include "MediaLibraryPanel.h"

#include "MediaItem.h"
#include "MediaListModel.h"
#include "Project.h"
#include "ThumbnailCache.h"

#include <QDragEnterEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QSlider>
#include <QSortFilterProxyModel>
#include <QStackedLayout>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>

namespace mf {

namespace {
// Empty-state label that also accepts file drops.
class DropLabel : public QLabel {
public:
    std::function<void(QStringList)> onDrop;
    using QLabel::QLabel;

protected:
    void dragEnterEvent(QDragEnterEvent* e) override
    {
        if (e->mimeData()->hasUrls())
            e->acceptProposedAction();
    }
    void dropEvent(QDropEvent* e) override
    {
        QStringList paths;
        for (const QUrl& u : e->mimeData()->urls())
            if (u.isLocalFile())
                paths << u.toLocalFile();
        if (!paths.isEmpty() && onDrop)
            onDrop(paths);
        e->acceptProposedAction();
    }
};
} // namespace

MediaLibraryPanel::MediaLibraryPanel(ThumbnailCache* thumbs, QWidget* parent)
    : QWidget(parent), m_thumbs(thumbs)
{
    m_model = new MediaListModel(this);
    m_proxy = new QSortFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);
    m_proxy->setFilterRole(MediaListModel::SearchRole);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);

    auto* importBtn = new QPushButton(tr("Import…"), this);
    importBtn->setProperty("primary", true);
    importBtn->setToolTip(tr("Import media files (Ctrl+I). You can also drag files here."));
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("Search media"));
    m_search->setClearButtonEnabled(true);
    m_zoom = new QSlider(Qt::Horizontal, this);
    m_zoom->setRange(110, 320);
    m_zoom->setValue(168);
    m_zoom->setFixedWidth(80);
    m_zoom->setToolTip(tr("Thumbnail size"));

    auto* top = new QHBoxLayout;
    top->setContentsMargins(6, 6, 6, 6);
    top->addWidget(importBtn);
    top->addWidget(m_search, 1);
    top->addWidget(m_zoom);

    m_view = new QListView(this);
    m_view->setModel(m_proxy);
    m_delegate = new MediaItemDelegate(thumbs, m_model, this);
    m_view->setItemDelegate(m_delegate);
    m_view->setViewMode(QListView::IconMode);
    m_view->setResizeMode(QListView::Adjust);
    m_view->setMovement(QListView::Static);
    m_view->setUniformItemSizes(true);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setMouseTracking(true);
    m_view->setSpacing(0);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    m_view->setDragDropMode(QAbstractItemView::DragDrop); // drag to the timeline, drop files from Explorer
    m_view->setDefaultDropAction(Qt::CopyAction);
    m_view->setAcceptDrops(true);
    m_view->setDropIndicatorShown(false);
    m_view->setLayoutMode(QListView::Batched); // stays fast with thousands of items
    applyTileWidth(m_zoom->value());

    auto* empty = new DropLabel(tr("<div style='color:#7c7f86'><p style='font-size:15px'>No media yet</p>"
                                   "<p>Drag files or folders here,<br>or click <b>Import…</b></p>"
                                   "<p style='font-size:11px'>Video · Audio · Images · SVG logos</p></div>"),
                                this);
    empty->setAlignment(Qt::AlignCenter);
    empty->setAcceptDrops(true);
    empty->onDrop = [this](const QStringList& p) { emit filesDropped(p); };
    m_empty = empty;

    auto* stackHost = new QWidget(this);
    m_stack = new QStackedLayout(stackHost);
    m_stack->addWidget(m_view);
    m_stack->addWidget(m_empty);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top);
    layout->addWidget(stackHost, 1);

    connect(importBtn, &QPushButton::clicked, this, &MediaLibraryPanel::importRequested);
    connect(m_search, &QLineEdit::textChanged, m_proxy, &QSortFilterProxyModel::setFilterFixedString);
    connect(m_zoom, &QSlider::valueChanged, this, &MediaLibraryPanel::applyTileWidth);
    connect(m_model, &MediaListModel::filesDropped, this, &MediaLibraryPanel::filesDropped);
    connect(m_view, &QListView::customContextMenuRequested, this, &MediaLibraryPanel::showContextMenu);
    connect(m_thumbs, &ThumbnailCache::thumbnailReady, m_view->viewport(), qOverload<>(&QWidget::update));
    connect(m_model, &QAbstractItemModel::rowsInserted, this, &MediaLibraryPanel::updateEmptyState);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, &MediaLibraryPanel::updateEmptyState);
    connect(m_model, &QAbstractItemModel::modelReset, this, &MediaLibraryPanel::updateEmptyState);
    connect(m_view->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& cur) { emit currentMediaChanged(cur.data(MediaListModel::IdRole).toString()); });
    updateEmptyState();
}

void MediaLibraryPanel::setProject(Project* project)
{
    m_model->setProject(project);
    emit currentMediaChanged({});
}

void MediaLibraryPanel::applyTileWidth(int w)
{
    m_delegate->setTileWidth(w);
    m_view->setGridSize(m_delegate->tileSize());
    m_view->doItemsLayout();
}

void MediaLibraryPanel::updateEmptyState()
{
    m_stack->setCurrentWidget(m_model->rowCount() == 0 ? static_cast<QWidget*>(m_empty) : m_view);
}

QStringList MediaLibraryPanel::selectedIds() const
{
    QStringList ids;
    for (const QModelIndex& i : m_view->selectionModel()->selectedIndexes())
        ids << i.data(MediaListModel::IdRole).toString();
    return ids;
}

QString MediaLibraryPanel::currentId() const
{
    return m_view->currentIndex().data(MediaListModel::IdRole).toString();
}

void MediaLibraryPanel::selectId(const QString& id)
{
    const QModelIndex idx = m_proxy->mapFromSource(m_model->indexForId(id));
    if (idx.isValid())
        m_view->setCurrentIndex(idx);
}

QRect MediaLibraryPanel::itemRect(const QString& id)
{
    const QModelIndex idx = m_proxy->mapFromSource(m_model->indexForId(id));
    if (!idx.isValid() || !m_view->isVisible())
        return {};
    m_view->scrollTo(idx);
    const QRect r = m_view->visualRect(idx).intersected(m_view->viewport()->rect());
    if (r.isEmpty())
        return {};
    return QRect(m_view->viewport()->mapTo(this, r.topLeft()), r.size());
}

void MediaLibraryPanel::showContextMenu(const QPoint& pos)
{
    const QModelIndex idx = m_view->indexAt(pos);
    QMenu menu(this);
    if (idx.isValid()) {
        const QString id = idx.data(MediaListModel::IdRole).toString();
        const bool missing = idx.data(MediaListModel::MissingRole).toBool();
        menu.addAction(tr("Append to Timeline"), this, [this] { emit appendToTimelineRequested(selectedIds()); })
            ->setEnabled(!missing);
        if (idx.data(MediaListModel::TypeRole).toInt() == int(MediaType::Image))
            menu.addAction(tr("Animate This Picture (AI)…"), this, [this, id] { emit animateRequested(id); })->setEnabled(!missing);
        if (idx.data(MediaListModel::TypeRole).toInt() == int(MediaType::Video)) {
            menu.addAction(tr("Create Proxy (540p)"), this, [this, id] { emit proxyRequested(id, true); })->setEnabled(!missing);
            menu.addAction(tr("Delete Proxy"), this, [this, id] { emit proxyRequested(id, false); });
        }
        menu.addSeparator();
        menu.addAction(tr("Show in Explorer"), this, [this, id] { emit revealRequested(id); })->setEnabled(!missing);
        menu.addAction(missing ? tr("Relink Missing File…") : tr("Replace File…"), this,
                       [this, id] { emit relinkRequested(id); });
        menu.addSeparator();
        menu.addAction(tr("Remove from Project"), this, [this] { emit removeRequested(selectedIds()); });
    } else {
        menu.addAction(tr("Import Media…"), this, &MediaLibraryPanel::importRequested);
    }
    menu.addSeparator();
    menu.addAction(tr("Find Missing Media in Folder…"), this, &MediaLibraryPanel::findMissingRequested);
    menu.exec(m_view->viewport()->mapToGlobal(pos));
}

} // namespace mf
