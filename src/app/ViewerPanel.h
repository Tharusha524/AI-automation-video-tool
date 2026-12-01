#pragma once

#include "MediaItem.h"

#include <QFutureWatcher>
#include <QImage>
#include <QWidget>

namespace mf {

// Preview monitor. In Phase 2 it shows a high-quality still of the selected
// media (poster frame for video). Timeline playback replaces this in Phase 3.
class ViewerPanel : public QWidget {
    Q_OBJECT
public:
    explicit ViewerPanel(QWidget* parent = nullptr);
    ~ViewerPanel() override;

    void showMedia(const MediaItem* item); // nullptr clears
    const QImage& image() const { return m_image; }

signals:
    void previewReady();

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QImage m_image;
    QString m_title;
    QString m_subtitle;
    QString m_error;
    quint64 m_generation = 0;
};

} // namespace mf
