#pragma once

#include <QAbstractListModel>
#include <QPointer>
#include <QStyledItemDelegate>

namespace mf {

// Drag-and-drop format for media items (newline-separated media ids).
inline constexpr const char* kMediaMimeType = "application/x-motionforge-media";

class Project;
class ThumbnailCache;

class MediaListModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles { IdRole = Qt::UserRole + 1, TypeRole, MissingRole, SearchRole };

    explicit MediaListModel(QObject* parent = nullptr);

    void setProject(Project* project);
    Project* project() const { return m_project; }
    QModelIndex indexForId(const QString& id) const;

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    // External file drops (Explorer -> library).
    QStringList mimeTypes() const override;
    QMimeData* mimeData(const QModelIndexList& indexes) const override;
    Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }
    Qt::DropActions supportedDropActions() const override;
    bool canDropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                         const QModelIndex& parent) const override;
    bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                      const QModelIndex& parent) override;

signals:
    void filesDropped(const QStringList& paths);

private:
    QPointer<Project> m_project;
    QList<QMetaObject::Connection> m_connections;
};

class MediaItemDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    MediaItemDelegate(ThumbnailCache* thumbs, MediaListModel* source, QObject* parent = nullptr);

    void setTileWidth(int w) { m_tileWidth = w; }
    int tileWidth() const { return m_tileWidth; }
    QSize tileSize() const;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    ThumbnailCache* m_thumbs;
    MediaListModel* m_source;
    int m_tileWidth = 168;
};

} // namespace mf
