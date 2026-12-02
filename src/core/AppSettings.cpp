#include "AppSettings.h"

#include <QDir>
#include <QFileInfo>

#include <algorithm>

namespace mf {

namespace {
AppSettings* g_settings = nullptr;
constexpr int kMaxRecent = 12;
const QString kWorkspacePrefix = QStringLiteral("workspaces/");
} // namespace

QString performanceProfileName(PerformanceProfile p)
{
    switch (p) {
    case PerformanceProfile::Performance: return QStringLiteral("Performance");
    case PerformanceProfile::Balanced: return QStringLiteral("Balanced");
    case PerformanceProfile::Quality: return QStringLiteral("Quality");
    }
    return QStringLiteral("Balanced");
}

QString performanceProfileDescription(PerformanceProfile p)
{
    switch (p) {
    case PerformanceProfile::Performance:
        return QStringLiteral("Fastest and lightest. Quarter-resolution preview, 512 MB frame cache, "
                              "always uses proxies, 2 background threads.");
    case PerformanceProfile::Balanced:
        return QStringLiteral("Recommended. Half-resolution preview, 1 GB frame cache, proxies for "
                              "footage above 1080p, 4 background threads.");
    case PerformanceProfile::Quality:
        return QStringLiteral("Best preview quality. Full-resolution preview, 2 GB frame cache, "
                              "6 background threads. Uses more memory and CPU.");
    }
    return {};
}

AppSettings::AppSettings(const QString& iniPath)
    : m_s(std::make_unique<QSettings>(iniPath, QSettings::IniFormat))
{
}

AppSettings::~AppSettings() = default;

AppSettings* AppSettings::global() { return g_settings; }
void AppSettings::setGlobal(AppSettings* s) { g_settings = s; }

QString AppSettings::customFolder(Folder f) const
{
    return m_s->value(QStringLiteral("paths/") + AppPaths::folderKey(f)).toString();
}

QString AppSettings::folder(Folder f) const
{
    QString p = customFolder(f);
    if (p.isEmpty())
        p = AppPaths::defaultFolder(f);
    QDir().mkpath(p);
    return QDir::cleanPath(p);
}

void AppSettings::setCustomFolder(Folder f, const QString& path)
{
    const QString key = QStringLiteral("paths/") + AppPaths::folderKey(f);
    if (path.isEmpty() || QDir::cleanPath(path) == AppPaths::defaultFolder(f))
        m_s->remove(key);
    else
        m_s->setValue(key, QDir::cleanPath(path));
}

int AppSettings::autosaveIntervalSec() const { return m_s->value(QStringLiteral("autosave/intervalSec"), 120).toInt(); }
void AppSettings::setAutosaveIntervalSec(int s) { m_s->setValue(QStringLiteral("autosave/intervalSec"), std::max(0, s)); }
int AppSettings::autosaveKeep() const { return m_s->value(QStringLiteral("autosave/keep"), 10).toInt(); }
void AppSettings::setAutosaveKeep(int n) { m_s->setValue(QStringLiteral("autosave/keep"), std::max(1, n)); }
int AppSettings::backupKeep() const { return m_s->value(QStringLiteral("backup/keep"), 5).toInt(); }
void AppSettings::setBackupKeep(int n) { m_s->setValue(QStringLiteral("backup/keep"), std::max(0, n)); }

PerformanceProfile AppSettings::profile() const
{
    const int v = m_s->value(QStringLiteral("performance/profile"), int(PerformanceProfile::Balanced)).toInt();
    return v >= 0 && v <= 2 ? PerformanceProfile(v) : PerformanceProfile::Balanced;
}

void AppSettings::setProfile(PerformanceProfile p) { m_s->setValue(QStringLiteral("performance/profile"), int(p)); }

int AppSettings::importThreads() const
{
    switch (profile()) {
    case PerformanceProfile::Performance: return 2;
    case PerformanceProfile::Balanced: return 4;
    case PerformanceProfile::Quality: return 6;
    }
    return 4;
}

qint64 AppSettings::memoryCacheBytes() const
{
    constexpr qint64 MB = 1024LL * 1024LL;
    switch (profile()) {
    case PerformanceProfile::Performance: return 512 * MB;
    case PerformanceProfile::Balanced: return 1024 * MB;
    case PerformanceProfile::Quality: return 2048 * MB;
    }
    return 1024 * MB;
}

qint64 AppSettings::diskCacheLimitBytes() const
{
    return m_s->value(QStringLiteral("performance/diskCacheLimit"), 20LL * 1024 * 1024 * 1024).toLongLong();
}

void AppSettings::setDiskCacheLimitBytes(qint64 bytes) { m_s->setValue(QStringLiteral("performance/diskCacheLimit"), bytes); }

QHash<QString, double> AppSettings::encoderBenchmark() const
{
    QHash<QString, double> out;
    const QVariantMap m = m_s->value(QStringLiteral("export/encoderFps")).toMap();
    for (auto it = m.cbegin(); it != m.cend(); ++it)
        out[it.key()] = it.value().toDouble();
    return out;
}

void AppSettings::setEncoderBenchmark(const QHash<QString, double>& fps)
{
    QVariantMap m;
    for (auto it = fps.cbegin(); it != fps.cend(); ++it)
        m[it.key()] = it.value();
    m_s->setValue(QStringLiteral("export/encoderFps"), m);
}

QStringList AppSettings::exportsInProgress() const
{
    return m_s->value(QStringLiteral("export/inProgress")).toStringList();
}

void AppSettings::setExportsInProgress(const QStringList& parts)
{
    m_s->setValue(QStringLiteral("export/inProgress"), parts);
    m_s->sync(); // must survive a crash
}

QString AppSettings::lastExportPreset() const { return m_s->value(QStringLiteral("export/preset")).toString(); }
void AppSettings::setLastExportPreset(const QString& id) { m_s->setValue(QStringLiteral("export/preset"), id); }
int AppSettings::exportQuality() const { return std::clamp(m_s->value(QStringLiteral("export/quality"), 2).toInt(), 0, 2); }
void AppSettings::setExportQuality(int q) { m_s->setValue(QStringLiteral("export/quality"), q); }

bool AppSettings::autoEditShow() const { return m_s->value(QStringLiteral("autoedit/show"), true).toBool(); }
void AppSettings::setAutoEditShow(bool on) { m_s->setValue(QStringLiteral("autoedit/show"), on); }

QString AppSettings::aiModelPath(const QString& id) const
{
    return m_s->value(QStringLiteral("ai/models/") + id).toString();
}

void AppSettings::setAiModelPath(const QString& id, const QString& path)
{
    if (path.isEmpty())
        m_s->remove(QStringLiteral("ai/models/") + id);
    else
        m_s->setValue(QStringLiteral("ai/models/") + id, path);
}

qint64 AppSettings::lastStartMsecs() const { return m_s->value(QStringLiteral("app/lastStart"), 0).toLongLong(); }
void AppSettings::setLastStartMsecs(qint64 ms) { m_s->setValue(QStringLiteral("app/lastStart"), ms); }

QStringList AppSettings::recentProjects() const
{
    return m_s->value(QStringLiteral("recent/projects")).toStringList();
}

void AppSettings::addRecentProject(const QString& path)
{
    const QString clean = QDir::cleanPath(path);
    QStringList list = recentProjects();
    list.removeIf([&](const QString& p) { return p.compare(clean, Qt::CaseInsensitive) == 0; });
    list.prepend(clean);
    while (list.size() > kMaxRecent)
        list.removeLast();
    m_s->setValue(QStringLiteral("recent/projects"), list);
}

void AppSettings::removeRecentProject(const QString& path)
{
    const QString clean = QDir::cleanPath(path);
    QStringList list = recentProjects();
    list.removeIf([&](const QString& p) { return p.compare(clean, Qt::CaseInsensitive) == 0; });
    m_s->setValue(QStringLiteral("recent/projects"), list);
}

QByteArray AppSettings::windowGeometry() const { return m_s->value(QStringLiteral("ui/geometry")).toByteArray(); }
void AppSettings::setWindowGeometry(const QByteArray& g) { m_s->setValue(QStringLiteral("ui/geometry"), g); }
QByteArray AppSettings::windowState() const { return m_s->value(QStringLiteral("ui/state")).toByteArray(); }
void AppSettings::setWindowState(const QByteArray& s) { m_s->setValue(QStringLiteral("ui/state"), s); }

QStringList AppSettings::workspaceNames() const
{
    m_s->beginGroup(QStringLiteral("workspaces"));
    QStringList keys = m_s->childKeys();
    m_s->endGroup();
    // Names are stored percent-encoded so any characters are allowed.
    QStringList names;
    for (const QString& k : keys)
        names << QString::fromUtf8(QByteArray::fromPercentEncoding(k.toUtf8()));
    names.sort(Qt::CaseInsensitive);
    return names;
}

QByteArray AppSettings::workspace(const QString& name) const
{
    return m_s->value(kWorkspacePrefix + QString::fromLatin1(name.toUtf8().toPercentEncoding())).toByteArray();
}

void AppSettings::saveWorkspace(const QString& name, const QByteArray& state)
{
    m_s->setValue(kWorkspacePrefix + QString::fromLatin1(name.toUtf8().toPercentEncoding()), state);
}

void AppSettings::removeWorkspace(const QString& name)
{
    m_s->remove(kWorkspacePrefix + QString::fromLatin1(name.toUtf8().toPercentEncoding()));
}

void AppSettings::sync() { m_s->sync(); }
QString AppSettings::fileName() const { return m_s->fileName(); }

} // namespace mf
