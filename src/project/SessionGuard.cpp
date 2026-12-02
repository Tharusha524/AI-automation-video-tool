#include "SessionGuard.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <iterator>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace mf {

SessionGuard::SessionGuard(const QString& sessionsDir) : m_dir(sessionsDir)
{
    m_writer = std::thread([this] { writerLoop(); });
}

SessionGuard::~SessionGuard()
{
    {
        std::lock_guard lk(m_mutex);
        m_stop = true;
    }
    m_cv.notify_all();
    m_writer.join(); // writes anything still pending first
}

void SessionGuard::writerLoop()
{
    std::unique_lock lk(m_mutex);
    for (;;) {
        m_cv.wait(lk, [this] { return m_pending.has_value() || m_stop; });
        if (!m_pending && m_stop)
            return;
        const SessionInfo info = *m_pending;
        m_pending.reset();
        m_writing = true;
        lk.unlock();
        writeLockFile(info);
        lk.lock();
        m_writing = false;
        m_cv.notify_all();
    }
}

void SessionGuard::writeAsync(const SessionInfo& info)
{
    {
        std::lock_guard lk(m_mutex);
        m_pending = info; // a newer state replaces one not yet written
    }
    m_cv.notify_all();
}

void SessionGuard::flush()
{
    std::unique_lock lk(m_mutex);
    m_cv.wait(lk, [this] { return !m_pending && !m_writing; });
}

bool SessionGuard::begin()
{
    QDir().mkpath(m_dir);
    m_info = {};
    m_info.pid = QCoreApplication::applicationPid();
    m_info.exeName = QFileInfo(QCoreApplication::applicationFilePath()).fileName();
    m_info.started = QDateTime::currentDateTime();
    m_info.lockFile = QDir(m_dir).filePath(QStringLiteral("session_%1.json").arg(m_info.pid));
    m_active = writeLockFile(m_info);
    return m_active;
}

void SessionGuard::update(const QString& projectPath, const QString& projectName, const QString& autosavePath)
{
    if (!m_active)
        return;
    m_info.projectPath = projectPath;
    m_info.projectName = projectName;
    if (autosavePath != m_info.autosavePath) {
        m_info.autosavePath = autosavePath;
        m_info.autosaveTime = autosavePath.isEmpty() ? QDateTime() : QDateTime::currentDateTime();
    }
    writeAsync(m_info);
}

void SessionGuard::endCleanly()
{
    flush(); // no write may land after the removal
    if (m_active)
        QFile::remove(m_info.lockFile);
    m_active = false;
}

QVector<SessionInfo> SessionGuard::findCrashedSessions() const
{
    QVector<SessionInfo> out;
    QDir dir(m_dir);
    const QStringList files = dir.entryList({QStringLiteral("session_*.json")}, QDir::Files, QDir::Time);
    for (const QString& name : files) {
        const QString path = dir.filePath(name);
        if (m_active && QFileInfo(path) == QFileInfo(m_info.lockFile))
            continue;
        SessionInfo info;
        if (!readLockFile(path, &info)) {
            QFile::remove(path); // unreadable leftover
            continue;
        }
        if (!isProcessAlive(info.pid, info.exeName))
            out.push_back(info);
    }
    return out;
}

void SessionGuard::discard(const SessionInfo& session)
{
    QFile::remove(session.lockFile);
}

bool SessionGuard::isProcessAlive(qint64 pid, const QString& expectedExeName)
{
    if (pid <= 0)
        return false;
#ifdef Q_OS_WIN
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    if (!h)
        return GetLastError() == ERROR_ACCESS_DENIED; // exists but belongs to someone else
    DWORD code = 0;
    bool alive = GetExitCodeProcess(h, &code) && code == STILL_ACTIVE;
    if (alive && !expectedExeName.isEmpty()) {
        // Guard against PID reuse by another program.
        wchar_t buf[MAX_PATH * 2];
        DWORD len = DWORD(std::size(buf));
        if (QueryFullProcessImageNameW(h, 0, buf, &len)) {
            const QString exe = QFileInfo(QString::fromWCharArray(buf, int(len))).fileName();
            alive = exe.compare(expectedExeName, Qt::CaseInsensitive) == 0;
        }
    }
    CloseHandle(h);
    return alive;
#else
    Q_UNUSED(expectedExeName);
    return QFileInfo::exists(QStringLiteral("/proc/%1").arg(pid));
#endif
}

bool SessionGuard::writeLockFile(const SessionInfo& info)
{
    QJsonObject o;
    o[QStringLiteral("pid")] = info.pid;
    o[QStringLiteral("exe")] = info.exeName;
    o[QStringLiteral("started")] = info.started.toString(Qt::ISODate);
    o[QStringLiteral("projectPath")] = info.projectPath;
    o[QStringLiteral("projectName")] = info.projectName;
    o[QStringLiteral("autosavePath")] = info.autosavePath;
    o[QStringLiteral("autosaveTime")] = info.autosaveTime.toString(Qt::ISODate);
    QSaveFile f(info.lockFile);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(o).toJson());
    return f.commit();
}

bool SessionGuard::readLockFile(const QString& file, SessionInfo* out)
{
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return false;
    const QJsonObject o = doc.object();
    out->lockFile = file;
    out->pid = o.value(QStringLiteral("pid")).toInteger();
    out->exeName = o.value(QStringLiteral("exe")).toString();
    out->started = QDateTime::fromString(o.value(QStringLiteral("started")).toString(), Qt::ISODate);
    out->projectPath = o.value(QStringLiteral("projectPath")).toString();
    out->projectName = o.value(QStringLiteral("projectName")).toString();
    out->autosavePath = o.value(QStringLiteral("autosavePath")).toString();
    out->autosaveTime = QDateTime::fromString(o.value(QStringLiteral("autosaveTime")).toString(), Qt::ISODate);
    return out->pid > 0;
}

} // namespace mf
