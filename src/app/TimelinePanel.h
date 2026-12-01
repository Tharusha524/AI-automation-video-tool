#pragma once

#include <QWidget>

class QScrollBar;
class QToolButton;
class QLabel;

namespace mf {

class Project;
class ThumbnailCache;
class TimelineWidget;
class WaveformCache;

// Timeline dock: toolbar + timeline editor + horizontal scrollbar.
class TimelinePanel : public QWidget {
    Q_OBJECT
public:
    TimelinePanel(ThumbnailCache* thumbs, WaveformCache* waves, QWidget* parent = nullptr);

    TimelineWidget* timeline() const { return m_timeline; }
    void setProject(Project* project);

private:
    void syncScrollbar();

    TimelineWidget* m_timeline;
    QScrollBar* m_hscroll;
    QToolButton* m_snap;
    QLabel* m_info;
    bool m_syncing = false;
};

} // namespace mf
