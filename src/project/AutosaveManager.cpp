#include "AutosaveManager.h"

#include "Project.h"
#include "ProjectStore.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QtConcurrent>
#include <QDir>
#include <QFile>

#include <algorithm>

namespace mf {

AutosaveManager::AutosaveManager(const QString& autosaveRoot, QObject* parent)
    : QObject(parent), m_root(autosaveRoot)
{
    m_timer.setTimerType(Qt::VeryCoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, [this] { autosaveInBackground(); });
}

AutosaveManager::~AutosaveManager()
{
    m_watcher.waitForFinished(); // never leave a half-written autosave
}

void AutosaveManager::setProject(Project* project)
{
    m_project = project;
    m_lastPath.clear();
    m_lastRevision = project ? project->revision() : 0;
}

void AutosaveManager::setIntervalSeconds(int seconds)
{
    if (seconds <= 0) {
        m_timer.stop();
        return;
    }
    m_timer.start(seconds * 1000);
}

void AutosaveManager::setKeep(int count)
{
    m_keep = std::max(1, count);
}

bool AutosaveManager::autosaveNow(QString* error)
{
    if (!m_project || m_project->revision() == m_lastRevision || !m_project->isModified())
        return false;

    const QString dir = QDir(m_root).filePath(m_project->id());
    QDir().mkpath(dir);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    const QString path = QDir(dir).filePath(QStringLiteral("autosave_%1.mfproj").arg(stamp));

    SaveOptions opt;
    opt.originPath = m_project->filePath();
    QString err;
    if (!ProjectStore::save(*m_project, path, opt, &err)) {
        qWarning() << "Autosave failed:" << err;
        if (error)
            *error = err;
        emit autosaveFailed(err);
        return false;
    }
    m_lastRevision = m_project->revision();
    m_lastPath = path;

    const QStringList all = listAutosaves(m_root, m_project->id());
    for (int i = m_keep; i < all.size(); ++i)
        QFile::remove(all[i]);

    emit autosaved(path);
    return true;
}

bool AutosaveManager::autosaveInBackground()
{
    if (m_saving || !m_project || m_project->revision() == m_lastRevision || !m_project->isModified())
        return false;
    const QString dir = QDir(m_root).filePath(m_project->id());
    QDir().mkpath(dir);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    const QString path = QDir(dir).filePath(QStringLiteral("autosave_%1.mfproj").arg(stamp));
    // Snapshot on this (UI) thread; write it on a worker.
    std::shared_ptr<Project> snap(m_project->snapshotForSave().release(), [](Project* p) { p->deleteLater(); });
    // The worker only reads this private copy; it is created and destroyed here.
    const quint64 revision = m_project->revision();
    const QString projectId = m_project->id();
    SaveOptions opt;
    opt.originPath = m_project->filePath();
    m_saving = true;
    auto errorText = std::make_shared<QString>();
    m_watcher.disconnect();
    connect(&m_watcher, &QFutureWatcher<QString>::finished, this, [this, path, errorText, revision, projectId, snap]() mutable {
        snap.reset();
        finishBackgroundSave(path, *errorText, revision, projectId);
    });
    m_watcher.setFuture(QtConcurrent::run([snap, path, opt, errorText]() {
        QString err;
        if (!ProjectStore::save(*snap, path, opt, &err))
            *errorText = err.isEmpty() ? QStringLiteral("Unknown error") : err;
        return path;
    }));
    return true;
}

void AutosaveManager::finishBackgroundSave(const QString& path, const QString& error, quint64 revision,
                                           const QString& projectId)
{
    m_saving = false;
    if (!error.isEmpty()) {
        qWarning() << "Autosave failed:" << error;
        emit autosaveFailed(error);
        return;
    }
    const QStringList all = listAutosaves(m_root, projectId);
    for (int i = m_keep; i < all.size(); ++i)
        QFile::remove(all[i]);
    if (!m_project || m_project->id() != projectId)
        return; // the project was closed meanwhile; its autosave is still kept
    m_lastRevision = revision;
    m_lastPath = path;
    emit autosaved(path);
}

void AutosaveManager::waitForBackgroundSave()
{
    if (m_saving) {
        m_watcher.waitForFinished();
        QCoreApplication::processEvents(); // delivers finished()
    }
}

QStringList AutosaveManager::listAutosaves(const QString& autosaveRoot, const QString& projectId)
{
    QDir dir(QDir(autosaveRoot).filePath(projectId));
    const QStringList names = dir.entryList({QStringLiteral("autosave_*.mfproj")}, QDir::Files, QDir::Name | QDir::Reversed);
    QStringList out;
    for (const QString& n : names)
        out << dir.filePath(n);
    return out;
}

} // namespace mf
