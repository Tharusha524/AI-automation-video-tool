#include "AppPaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>

namespace mf {

namespace {
QString g_root;

bool isUsableDrive(const QString& root)
{
    QStorageInfo info(root);
    return info.isValid() && info.isReady() && !info.isReadOnly();
}
} // namespace

QString AppPaths::resolveDataRoot(const QString& exeDir)
{
    const QString env = qEnvironmentVariable("MOTIONFORGE_DATA_ROOT");
    if (!env.isEmpty())
        return QDir::cleanPath(env);

    if (!exeDir.isEmpty()) {
        const QString ini = QDir(exeDir).filePath(QStringLiteral("motionforge.ini"));
        if (QFileInfo::exists(ini)) {
            QSettings s(ini, QSettings::IniFormat);
            const QString root = s.value(QStringLiteral("dataRoot")).toString();
            if (!root.isEmpty())
                return QDir::cleanPath(QDir(exeDir).absoluteFilePath(root));
        }
    }

#ifdef Q_OS_WIN
    if (isUsableDrive(QStringLiteral("D:/")))
        return QStringLiteral("D:/MotionForge");
#endif
    return QDir::cleanPath(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                           + QStringLiteral("/MotionForge"));
}

void AppPaths::initialize(const QString& explicitRoot)
{
    const QString exeDir = QCoreApplication::instance() ? QCoreApplication::applicationDirPath() : QString();
    g_root = explicitRoot.isEmpty() ? resolveDataRoot(exeDir) : QDir::cleanPath(explicitRoot);
    QDir().mkpath(g_root);
}

QString AppPaths::dataRoot()
{
    if (g_root.isEmpty())
        initialize();
    return g_root;
}

QString AppPaths::folderKey(Folder f)
{
    switch (f) {
    case Folder::Projects: return QStringLiteral("Projects");
    case Folder::Autosave: return QStringLiteral("Autosave");
    case Folder::Backups: return QStringLiteral("Backups");
    case Folder::Cache: return QStringLiteral("Cache");
    case Folder::Proxies: return QStringLiteral("Proxies");
    case Folder::Renders: return QStringLiteral("Renders");
    case Folder::Models: return QStringLiteral("Models");
    case Folder::Logs: return QStringLiteral("Logs");
    case Folder::Temp: return QStringLiteral("Temp");
    case Folder::Sessions: return QStringLiteral("Sessions");
    }
    return QStringLiteral("Misc");
}

QString AppPaths::defaultFolder(Folder f)
{
    return dataRoot() + QLatin1Char('/') + folderKey(f);
}

QString AppPaths::settingsFile()
{
    return dataRoot() + QStringLiteral("/settings.ini");
}

} // namespace mf
