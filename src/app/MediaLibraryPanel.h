#pragma once

#include <QWidget>

class QLineEdit;
class QListView;
class QSlider;
class QSortFilterProxyModel;
class QStackedLayout;
class QLabel;

namespace mf {

class MediaItemDelegate;
class MediaListModel;
class Project;
class ThumbnailCache;

class MediaLibraryPanel : public QWidget {
    Q_OBJECT
public:
    MediaLibraryPanel(ThumbnailCache* thumbs, QWidget* parent = nullptr);

    void setProject(Project* project);
    QStringList selectedIds() const;
    QString currentId() const;
    void selectId(const QString& id);
    // Where this media item's tile is (panel coordinates), scrolled into view
    // first; empty if it is not shown (e.g. hidden by the search filter).
    QRect itemRect(const QString& id);
    QListView* view() const { return m_view; }

signals:
    void importRequested();
    void filesDropped(const QStringList& paths);
    void currentMediaChanged(const QString& id);
    void removeRequested(const QStringList& ids);
    void relinkRequested(const QString& id);
    void findMissingRequested();
    void revealRequested(const QString& id);
    void appendToTimelineRequested(const QStringList& ids);
    void proxyRequested(const QString& id, bool create);
    void animateRequested(const QString& id); // a photo: "Animate This Picture (AI)…"

private:
    void updateEmptyState();
    void showContextMenu(const QPoint& pos);
    void applyTileWidth(int w);

    ThumbnailCache* m_thumbs;
    MediaListModel* m_model;
    QSortFilterProxyModel* m_proxy;
    MediaItemDelegate* m_delegate;
    QListView* m_view;
    QLineEdit* m_search;
    QSlider* m_zoom;
    QStackedLayout* m_stack;
    QLabel* m_empty;
};

} // namespace mf
