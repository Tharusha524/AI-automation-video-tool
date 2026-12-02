#pragma once

#include <QWidget>

class QListWidget;

namespace mf {

class AppSettings;

// Start screen: create/open projects and pick from recent ones.
class HomePage : public QWidget {
    Q_OBJECT
public:
    HomePage(AppSettings& settings, QWidget* parent = nullptr);
    void refresh();

signals:
    void newProjectRequested();
    void templateRequested();
    void autoEditRequested();
    void logoStudioRequested();
    void openProjectRequested();
    void openRecentRequested(const QString& path);

private:
    AppSettings& m_settings;
    QListWidget* m_recent;
};

} // namespace mf
