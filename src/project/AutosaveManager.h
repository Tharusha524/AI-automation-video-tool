#pragma once
// Periodically writes a snapshot of the open project to
// "<Autosave>/<project id>/autosave_<timestamp>.mfproj" when it has changed.
// Keeps the newest N snapshots per project.

#include <QObject>
#include <QFutureWatcher>
#include <QPointer>
#include <QTimer>

namespace mf {

class Project;

class AutosaveManager : public QObject {
    Q_OBJECT
public:
    explicit AutosaveManager(const QString& autosaveRoot, QObject* parent = nullptr);
    ~AutosaveManager() override;

    void setProject(Project* project);
    void setIntervalSeconds(int seconds); // 0 disables
    void setKeep(int count);
    void setAutosaveRoot(const QString& root) { m_root = root; }

    QString lastAutosavePath() const { return m_lastPath; }

    // Saves now if the project changed since the last autosave.
    // Returns true if a snapshot was written.
    bool autosaveNow(QString* error = nullptr);
    // Same, but writes in the background (the timer uses this): the editor
    // never waits for the disk. Returns false if nothing needed saving or a
    // background autosave is still running.
    bool autosaveInBackground();
    bool isSaving() const { return m_saving; }
    void waitForBackgroundSave();

    static QStringList listAutosaves(const QString& autosaveRoot, const QString& projectId); // newest first

signals:
    void autosaved(const QString& path);
    void autosaveFailed(const QString& error);

private:
    QString m_root;
    QPointer<Project> m_project;
    QTimer m_timer;
    quint64 m_lastRevision = 0;
    QString m_lastPath;
    int m_keep = 10;
    bool m_saving = false;
    QFutureWatcher<QString> m_watcher;
    void finishBackgroundSave(const QString& path, const QString& error, quint64 revision, const QString& projectId);
};

} // namespace mf
