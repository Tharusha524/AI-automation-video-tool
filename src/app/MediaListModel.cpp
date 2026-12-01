#include "MediaListModel.h"

#include "Project.h"
#include "ThumbnailCache.h"

#include <QFileInfo>
#include <QMimeData>
#include <QPainter>
#include <QPainterPath>
#include <QUrl>

namespace mf {

// ============================================================== model
MediaListModel::MediaListModel(QObject* parent) : QAbstractListModel(parent) {}

void MediaListModel::setProject(Project* project)
{
    beginResetModel();
    for (const auto& c : m_connections)
        disconnect(c);
    m_connections.clear();
    m_project = project;
    if (project) {
        m_connections << connect(project, &Project::mediaAboutToBeInserted, this,
                                 [this](int i) { beginInsertRows({}, i, i); });
        m_connections << connect(project, &Project::mediaInserted, this, [this](int) { endInsertRows(); });
        m_connections << connect(project, &Project::mediaAboutToBeRemoved, this,
                                 [this](int i) { beginRemoveRows({}, i, i); });
        m_connections << connect(project, &Project::mediaRemoved, this, [this](int) { endRemoveRows(); });
        m_connections << connect(project, &Project::mediaChanged, this, [this](int i) {
            const QModelIndex idx = index(i);
            emit dataChanged(idx, idx);
        });
    }
    endResetModel();
}

QModelIndex MediaListModel::indexForId(const QString& id) const
{
    if (!m_project)
        return {};
    const int i = m_project->indexOfMedia(id);
    return i >= 0 ? index(i) : QModelIndex();
}

int MediaListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() || !m_project ? 0 : m_project->mediaCount();
}

QVariant MediaListModel::data(const QModelIndex& index, int role) const
{
    if (!m_project || !index.isValid() || index.row() >= m_project->mediaCount())
        return {};
    const MediaItem& m = m_project->media()[index.row()];
    switch (role) {
    case Qt::DisplayRole:
        return m.displayName();
    case Qt::ToolTipRole: {
        QString tip = QStringLiteral("<b>%1</b><br>%2<br>%3")
                          .arg(m.displayName().toHtmlEscaped(), mediaTypeName(m.type), m.path.toHtmlEscaped());
        if (m.missing)
            tip += QStringLiteral("<br><span style='color:#e5534b'>File is missing — right-click to relink</span>");
        return tip;
    }
    case IdRole: return m.id;
    case TypeRole: return int(m.type);
    case MissingRole: return m.missing;
    case SearchRole: return m.displayName() + QLatin1Char(' ') + mediaTypeName(m.type);
    default: return {};
    }
}

Qt::ItemFlags MediaListModel::flags(const QModelIndex& index) const
{
    Qt::ItemFlags f = Qt::ItemIsDropEnabled;
    if (index.isValid())
        f |= Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
    return f;
}

QStringList MediaListModel::mimeTypes() const
{
    return {QStringLiteral("text/uri-list")};
}

QMimeData* MediaListModel::mimeData(const QModelIndexList& indexes) const
{
    QStringList ids;
    for (const QModelIndex& i : indexes)
        if (i.isValid())
            ids << i.data(IdRole).toString();
    auto* md = new QMimeData;
    md->setData(QString::fromLatin1(kMediaMimeType), ids.join(QLatin1Char('\n')).toUtf8());
    return md;
}

Qt::DropActions MediaListModel::supportedDropActions() const
{
    return Qt::CopyAction | Qt::LinkAction;
}

bool MediaListModel::canDropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex&) const
{
    return data && data->hasUrls();
}

bool MediaListModel::dropMimeData(const QMimeData* data, Qt::DropAction, int, int, const QModelIndex&)
{
    if (!data || !data->hasUrls())
        return false;
    QStringList paths;
    for (const QUrl& url : data->urls())
        if (url.isLocalFile())
            paths << url.toLocalFile();
    if (paths.isEmpty())
        return false;
    emit filesDropped(paths);
    return false; // we don't insert rows here; the import does that asynchronously
}

// ============================================================ delegate
MediaItemDelegate::MediaItemDelegate(ThumbnailCache* thumbs, MediaListModel* source, QObject* parent)
    : QStyledItemDelegate(parent), m_thumbs(thumbs), m_source(source)
{
}

QSize MediaItemDelegate::tileSize() const
{
    const int thumbH = m_tileWidth * 9 / 16;
    return {m_tileWidth + 12, thumbH + 40};
}

QSize MediaItemDelegate::sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const
{
    return tileSize();
}

void MediaItemDelegate::paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const
{
    Project* project = m_source->project();
    if (!project)
        return;
    const MediaItem* item = project->findMedia(index.data(MediaListModel::IdRole).toString());
    if (!item)
        return;

    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->setRenderHint(QPainter::SmoothPixmapTransform);

    const QRect r = option.rect.adjusted(6, 6, -6, -4);
    const bool selected = option.state & QStyle::State_Selected;
    const bool hovered = option.state & QStyle::State_MouseOver;

    // Tile background
    QPainterPath tile;
    tile.addRoundedRect(r, 6, 6);
    p->fillPath(tile, selected ? QColor(0x2a, 0x3f, 0x63) : hovered ? QColor(0x2a, 0x2c, 0x31) : QColor(0x22, 0x23, 0x27));

    // Thumbnail area (16:9)
    const QRect thumbRect(r.left() + 4, r.top() + 4, r.width() - 8, (r.width() - 8) * 9 / 16);
    p->fillRect(thumbRect, QColor(0x12, 0x13, 0x15));
    const QImage img = m_thumbs->cached(*item);
    if (!img.isNull()) {
        const QSize s = img.size().scaled(thumbRect.size(), Qt::KeepAspectRatio);
        const QRect target(thumbRect.center().x() - s.width() / 2, thumbRect.center().y() - s.height() / 2,
                           s.width(), s.height());
        p->drawImage(target, img);
    } else {
        m_thumbs->requestAsync(*item); // repainted when ready
        p->setPen(QColor(0x5c, 0x5f, 0x66));
        p->drawText(thumbRect, Qt::AlignCenter, QStringLiteral("…"));
    }

    // Badges: type + duration / resolution
    QFont small = option.font;
    small.setPointSizeF(small.pointSizeF() * 0.82);
    p->setFont(small);
    const QFontMetrics fm(small);
    auto badge = [&](const QString& text, Qt::Alignment corner, const QColor& bg) {
        const int w = fm.horizontalAdvance(text) + 10;
        const int h = fm.height() + 2;
        QRect b(0, 0, w, h);
        if (corner & Qt::AlignRight) b.moveRight(thumbRect.right() - 4); else b.moveLeft(thumbRect.left() + 4);
        if (corner & Qt::AlignBottom) b.moveBottom(thumbRect.bottom() - 4); else b.moveTop(thumbRect.top() + 4);
        QPainterPath path;
        path.addRoundedRect(b, 3, 3);
        p->fillPath(path, bg);
        p->setPen(Qt::white);
        p->drawText(b, Qt::AlignCenter, text);
    };
    QString typeText;
    switch (item->type) {
    case MediaType::Video: typeText = QStringLiteral("VIDEO"); break;
    case MediaType::Audio: typeText = QStringLiteral("AUDIO"); break;
    case MediaType::Image: typeText = QStringLiteral("IMAGE"); break;
    case MediaType::Vector: typeText = QStringLiteral("SVG"); break;
    default: typeText = QStringLiteral("?"); break;
    }
    badge(typeText, Qt::AlignLeft | Qt::AlignTop, QColor(0, 0, 0, 160));
    if (item->info.duration > 0)
        badge(time::toDisplayDuration(item->info.duration), Qt::AlignRight | Qt::AlignBottom, QColor(0, 0, 0, 170));
    else if (item->info.width > 0)
        badge(QStringLiteral("%1×%2").arg(item->info.width).arg(item->info.height), Qt::AlignRight | Qt::AlignBottom,
              QColor(0, 0, 0, 170));

    if (item->missing) {
        p->fillRect(thumbRect, QColor(0x40, 0x0c, 0x0c, 170));
        badge(QStringLiteral("MISSING"), Qt::AlignRight | Qt::AlignTop, QColor(0xe5, 0x53, 0x4b));
    }

    // Name
    p->setFont(option.font);
    p->setPen(item->missing ? QColor(0xe5, 0x53, 0x4b) : option.palette.color(QPalette::Text));
    const QRect nameRect(r.left() + 6, thumbRect.bottom() + 4, r.width() - 12, r.bottom() - thumbRect.bottom() - 4);
    p->drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                option.fontMetrics.elidedText(item->displayName(), Qt::ElideMiddle, nameRect.width()));

    if (selected) {
        p->setPen(QPen(QColor(0x3d, 0x8b, 0xfd), 1.5));
        p->setBrush(Qt::NoBrush);
        p->drawPath(tile);
    }
    p->restore();
}

} // namespace mf
