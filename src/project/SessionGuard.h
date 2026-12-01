#pragma once
// Crash detection. While the app runs it keeps a small lock file
// "<Sessions>/session_<pid>.json" that records the open project and the newest
// autosave. A clean exit deletes it. On the next start, any lock file whose
// process is no longer running means that session crashed, and the user is
// offered to recover from its autosave.

#include <QDateTime>
#include <QString>
#include <QVector>

namespace mf {

struct SessionInfo {
    QString lockFile;
    qint64 pid = 0;
    QString exeName;
    QDateTime started;
    QString projectPath;
    QString projectName;
    QString autosavePath;
    QDateTime autosaveTime;
};

class SessionGuard {
public:
    explicit SessionGuard(const QString& sessionsDir);

    bool begin();
    void update(const QString& projectPath, const QString& projectName, const QString& autosavePath);
    void endCleanly();
    bool isActive() const { return m_active; }
    QString lockFile() const { return m_info.lockFile; }

    // Lock files left behind by processes that are no longer running.
    QVector<SessionInfo> findCrashedSessions() const;
    static void discard(const SessionInfo& session);

    static bool isProcessAlive(qint64 pid, const QString& expectedExeName = {});
    static bool writeLockFile(const SessionInfo& info);
    static bool readLockFile(const QString& file, SessionInfo* out);

private:
    QString m_dir;
    SessionInfo m_info;
    bool m_active = false;
};

} // namespace mf
