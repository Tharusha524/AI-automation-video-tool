#pragma once
// Application settings stored in an INI file inside the data root (never in
// the registry or on C:).

#include "AppPaths.h"

#include <QByteArray>
#include <QHash>
#include <QSettings>
#include <QStringList>

#include <memory>

namespace mf {

enum class PerformanceProfile { Performance = 0, Balanced = 1, Quality = 2 };

QString performanceProfileName(PerformanceProfile p);
QString performanceProfileDescription(PerformanceProfile p);

class AppSettings {
public:
    explicit AppSettings(const QString& iniPath);
    ~AppSettings();

    // Process-wide instance (set in main / test setup).
    static AppSettings* global();
    static void setGlobal(AppSettings* s);

    // Folder in use (custom override or the default). Created on demand.
    QString folder(Folder f) const;
    QString customFolder(Folder f) const;
    void setCustomFolder(Folder f, const QString& path); // empty = default

    int autosaveIntervalSec() const;
    void setAutosaveIntervalSec(int s);
    int autosaveKeep() const;
    void setAutosaveKeep(int n);
    int backupKeep() const;
    void setBackupKeep(int n);

    PerformanceProfile profile() const;
    void setProfile(PerformanceProfile p);
    int importThreads() const;          // derived from the profile
    qint64 memoryCacheBytes() const;    // derived from the profile

    qint64 diskCacheLimitBytes() const;
    void setDiskCacheLimitBytes(qint64 bytes);

    // Export: measured encoder speeds (name -> fps, negative = failed) and
    // the last choices in the Export dialog.
    QHash<QString, double> encoderBenchmark() const;
    void setEncoderBenchmark(const QHash<QString, double>& fps);
    // Partial export files ("<file>.part") of exports still running; left
    // over only if the app was killed, and then deleted at the next start.
    QStringList exportsInProgress() const;
    void setExportsInProgress(const QStringList& parts);
    QString lastExportPreset() const;
    void setLastExportPreset(const QString& id);
    int exportQuality() const;
    void setExportQuality(int q);

    // Optional AI: where each model file is (empty = not set up).
    QString aiModelPath(const QString& modelId) const;
    void setAiModelPath(const QString& modelId, const QString& path);

    // When the app last started (crash-report detection).
    qint64 lastStartMsecs() const;
    void setLastStartMsecs(qint64 ms);

    // Auto Edit: show the editing step by step (on by default).
    bool autoEditShow() const;
    void setAutoEditShow(bool on);

    QStringList recentProjects() const;
    void addRecentProject(const QString& path);
    void removeRecentProject(const QString& path);

    QByteArray windowGeometry() const;
    void setWindowGeometry(const QByteArray& g);
    QByteArray windowState() const;
    void setWindowState(const QByteArray& s);

    QStringList workspaceNames() const;
    QByteArray workspace(const QString& name) const;
    void saveWorkspace(const QString& name, const QByteArray& state);
    void removeWorkspace(const QString& name);

    void sync();
    QString fileName() const;

private:
    std::unique_ptr<QSettings> m_s;
};

} // namespace mf
