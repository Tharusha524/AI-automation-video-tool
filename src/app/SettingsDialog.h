#pragma once

#include "AppPaths.h"
#include "SystemMonitor.h"

#include <QDialog>
#include <QMap>

class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTimer;

namespace mf {

class AppSettings;
class ThumbnailCache;

class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    SettingsDialog(AppSettings& settings, ThumbnailCache* thumbs, QWidget* parent = nullptr);
    void accept() override;

private:
    QWidget* createGeneralTab();
    QWidget* createStorageTab();
    QWidget* createPerformanceTab();
    void refreshMonitor();
    void refreshCacheUsage();

    AppSettings& m_settings;
    ThumbnailCache* m_thumbs;
    SystemMonitor m_monitor;
    QTimer* m_timer;

    QSpinBox* m_autosaveMinutes;
    QSpinBox* m_autosaveKeep;
    QSpinBox* m_backupKeep;
    QMap<Folder, QLineEdit*> m_folders;
    QLabel* m_cacheUsage;
    QComboBox* m_profile;
    QLabel* m_profileInfo;
    QLabel* m_cpu;
    QLabel* m_ram;
    QLabel* m_app;
    QLabel* m_gpu;
    QLabel* m_disk;
};

} // namespace mf
