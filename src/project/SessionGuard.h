#pragma once
// Crash detection. While the app runs it keeps a small lock file
// "<Sessions>/session_<pid>.json" that records the open project and the newest
// autosave. A clean exit deletes it. On the next start, any lock file whose
// process is no longer running means that session crashed, and the user is
// offered to recover from its autosave.

#include <QDateTime>
#include <QString>
#include <QVector>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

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
    ~SessionGuard();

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

    // Waits until queued lock-file writes are on disk (tests, clean exit).
    void flush();

private:
    // Lock-file updates are written by a background thread (latest wins):
    // a file flush on a busy hard disk can take seconds and must never
    // freeze the UI.
    void writeAsync(const SessionInfo& info);
    void writerLoop();

    QString m_dir;
    SessionInfo m_info;
    bool m_active = false;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::optional<SessionInfo> m_pending;
    bool m_writing = false;
    bool m_stop = false;
    std::thread m_writer;
};

} // namespace mf
