#pragma once
// Periodically writes a snapshot of the open project to
// "<Autosave>/<project id>/autosave_<timestamp>.mfproj" when it has changed.
// Keeps the newest N snapshots per project.

#include <QObject>
#include <QPointer>
#include <QTimer>

namespace mf {

class Project;

class AutosaveManager : public QObject {
    Q_OBJECT
public:
    explicit AutosaveManager(const QString& autosaveRoot, QObject* parent = nullptr);

    void setProject(Project* project);
    void setIntervalSeconds(int seconds); // 0 disables
    void setKeep(int count);
    void setAutosaveRoot(const QString& root) { m_root = root; }

    QString lastAutosavePath() const { return m_lastPath; }

    // Saves now if the project changed since the last autosave.
    // Returns true if a snapshot was written.
    bool autosaveNow(QString* error = nullptr);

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
};

} // namespace mf
