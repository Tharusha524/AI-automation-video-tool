#include "AppPaths.h"
#include "AppSettings.h"

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace mf;

TEST(AppPaths, EnvironmentOverrideWins)
{
    QTemporaryDir dir;
    qputenv("MOTIONFORGE_DATA_ROOT", dir.path().toLocal8Bit());
    EXPECT_EQ(AppPaths::resolveDataRoot({}), QDir::cleanPath(dir.path()));
    qunsetenv("MOTIONFORGE_DATA_ROOT");
}

TEST(AppPaths, PortableIniNextToExe)
{
    QTemporaryDir exeDir;
    {
        QSettings ini(QDir(exeDir.path()).filePath(QStringLiteral("motionforge.ini")), QSettings::IniFormat);
        ini.setValue(QStringLiteral("dataRoot"), QStringLiteral("UserData"));
    }
    EXPECT_EQ(AppPaths::resolveDataRoot(exeDir.path()), QDir::cleanPath(exeDir.path() + QStringLiteral("/UserData")));
}

TEST(AppPaths, DefaultsToDDriveOnThisMachine)
{
    // The target PC has a writable D: drive; C: must never be the default.
    const QString root = AppPaths::resolveDataRoot({});
    EXPECT_TRUE(root.startsWith(QStringLiteral("D:/"), Qt::CaseInsensitive)) << root.toStdString();
}

TEST(AppSettings, FoldersDefaultUnderDataRootAndCanBeOverridden)
{
    QTemporaryDir dir;
    AppSettings s(QDir(dir.path()).filePath(QStringLiteral("s.ini")));
    EXPECT_EQ(s.folder(Folder::Cache), AppPaths::defaultFolder(Folder::Cache));
    EXPECT_TRUE(QDir(s.folder(Folder::Cache)).exists());

    const QString custom = QDir(dir.path()).filePath(QStringLiteral("MyRenders"));
    s.setCustomFolder(Folder::Renders, custom);
    EXPECT_EQ(s.folder(Folder::Renders), QDir::cleanPath(custom));
    s.setCustomFolder(Folder::Renders, {});
    EXPECT_EQ(s.folder(Folder::Renders), AppPaths::defaultFolder(Folder::Renders));
}

TEST(AppSettings, ValuesPersist)
{
    QTemporaryDir dir;
    const QString ini = QDir(dir.path()).filePath(QStringLiteral("s.ini"));
    {
        AppSettings s(ini);
        s.setAutosaveIntervalSec(300);
        s.setProfile(PerformanceProfile::Performance);
        s.saveWorkspace(QStringLiteral("Editing / Wide"), QByteArray("state-1"));
        s.saveWorkspace(QStringLiteral("සිංහල"), QByteArray("state-2"));
        s.sync();
    }
    AppSettings s(ini);
    EXPECT_EQ(s.autosaveIntervalSec(), 300);
    EXPECT_EQ(s.profile(), PerformanceProfile::Performance);
    EXPECT_EQ(s.importThreads(), 2);
    EXPECT_EQ(s.workspaceNames(), (QStringList{QStringLiteral("Editing / Wide"), QStringLiteral("සිංහල")}));
    EXPECT_EQ(s.workspace(QStringLiteral("Editing / Wide")), QByteArray("state-1"));
    s.removeWorkspace(QStringLiteral("Editing / Wide"));
    EXPECT_EQ(s.workspaceNames().size(), 1);
}

TEST(AppSettings, RecentProjectsAreUniqueAndBounded)
{
    QTemporaryDir dir;
    AppSettings s(QDir(dir.path()).filePath(QStringLiteral("s.ini")));
    for (int i = 0; i < 20; ++i)
        s.addRecentProject(QStringLiteral("D:/p/%1.mfproj").arg(i));
    s.addRecentProject(QStringLiteral("d:/P/5.mfproj")); // same file, different case
    const QStringList r = s.recentProjects();
    EXPECT_EQ(r.size(), 12);
    EXPECT_EQ(r.first(), QStringLiteral("d:/P/5.mfproj"));
    EXPECT_EQ(std::count_if(r.begin(), r.end(),
                            [](const QString& p) {
                                return p.compare(QStringLiteral("D:/p/5.mfproj"), Qt::CaseInsensitive) == 0;
                            }),
              1);
}
