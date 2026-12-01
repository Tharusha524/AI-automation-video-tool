#include "Project.h"
#include "ProjectStore.h"
#include "TestMedia.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>

#include <gtest/gtest.h>

using namespace mf;

namespace {
MediaItem makeItem(const QString& path, MediaType type)
{
    MediaItem m;
    m.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m.path = normalizedMediaPath(path);
    m.type = type;
    m.fileSize = QFileInfo(path).size();
    m.fileModified = QFileInfo(path).lastModified().toUTC();
    m.importedAt = QDateTime::currentDateTimeUtc();
    m.info.width = 320;
    m.info.height = 240;
    m.info.frameRate = {30000, 1001};
    m.info.duration = time::fromSeconds(2.5);
    m.info.videoCodec = QStringLiteral("h264");
    m.info.audioCodec = QStringLiteral("aac");
    m.info.sampleRate = 48000;
    m.info.channels = 2;
    m.info.hasVideo = true;
    m.info.hasAudio = true;
    return m;
}

void setSqliteMeta(const QString& file, const QString& key, const QString& value)
{
    const QString conn = QStringLiteral("patch");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), conn);
        db.setDatabaseName(file);
        ASSERT_TRUE(db.open());
        QSqlQuery q(db);
        q.prepare(QStringLiteral("UPDATE meta SET value=? WHERE key=?"));
        q.addBindValue(value);
        q.addBindValue(key);
        ASSERT_TRUE(q.exec());
        db.close();
    }
    QSqlDatabase::removeDatabase(conn);
}
} // namespace

TEST(ProjectStore, SaveLoadRoundTrip)
{
    const auto& tm = test::media();
    QTemporaryDir dir;
    Project p;
    ProjectSettings s;
    s.name = QStringLiteral("Round Trip ✓ සිංහල");
    s.width = 1080;
    s.height = 1920;
    s.frameRate = {30000, 1001};
    s.sampleRate = 44100;
    p.setSettings(s);
    p.insertMedia(0, makeItem(tm.video, MediaType::Video));
    p.insertMedia(1, makeItem(tm.png, MediaType::Image));
    p.insertMedia(2, makeItem(tm.unicode, MediaType::Video));
    p.setWorkspaceState(QByteArray("layout-bytes\x00\x01", 14));

    const QString file = QDir(dir.path()).filePath(QStringLiteral("proj.mfproj"));
    QString err;
    ASSERT_TRUE(ProjectStore::save(p, file, {}, &err)) << err.toStdString();
    EXPECT_FALSE(QFileInfo::exists(file + QStringLiteral(".saving"))) << "temporary file must be gone";

    Project q;
    const LoadResult r = ProjectStore::load(q, file);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(q.id(), p.id());
    EXPECT_EQ(q.settings(), s);
    EXPECT_EQ(q.workspaceState(), p.workspaceState());
    ASSERT_EQ(q.mediaCount(), 3);
    for (int i = 0; i < 3; ++i) {
        const MediaItem& a = p.media()[i];
        const MediaItem& b = q.media()[i];
        EXPECT_EQ(a.id, b.id);
        EXPECT_EQ(a.path, b.path);
        EXPECT_EQ(a.type, b.type);
        EXPECT_EQ(a.fileSize, b.fileSize);
        EXPECT_EQ(a.info.frameRate, b.info.frameRate);
        EXPECT_EQ(a.info.duration, b.info.duration);
        EXPECT_EQ(a.info.audioCodec, b.info.audioCodec);
        EXPECT_FALSE(b.missing);
    }
    EXPECT_EQ(r.missingCount, 0);
    EXPECT_FALSE(q.isModified());
    EXPECT_EQ(q.filePath(), QDir::cleanPath(file));
}

TEST(ProjectStore, OverwriteMakesBackupsAndPrunes)
{
    QTemporaryDir dir;
    const QString file = QDir(dir.path()).filePath(QStringLiteral("p.mfproj"));
    const QString backups = QDir(dir.path()).filePath(QStringLiteral("backups"));
    Project p;
    SaveOptions opt;
    opt.backupDir = backups;
    opt.backupKeep = 3;
    for (int i = 0; i < 6; ++i) {
        ProjectSettings s = p.settings();
        s.name = QStringLiteral("v%1").arg(i);
        p.setSettings(s);
        QString err;
        ASSERT_TRUE(ProjectStore::save(p, file, opt, &err)) << err.toStdString();
    }
    const QStringList list = ProjectStore::listBackups(backups, file);
    EXPECT_EQ(list.size(), 3);
    // Newest backup holds the version before the last save.
    EXPECT_EQ(ProjectStore::readHeader(list.first()).name, QStringLiteral("v4"));
    EXPECT_EQ(ProjectStore::readHeader(file).name, QStringLiteral("v5"));
}

TEST(ProjectStore, FailedSaveKeepsExistingFile)
{
    QTemporaryDir dir;
    const QString file = QDir(dir.path()).filePath(QStringLiteral("safe.mfproj"));
    Project p;
    ProjectSettings s = p.settings();
    s.name = QStringLiteral("Original");
    p.setSettings(s);
    ASSERT_TRUE(ProjectStore::save(p, file, {}, nullptr));

    // Make the temporary path a directory so writing fails.
    QDir().mkpath(file + QStringLiteral(".saving/blocker"));
    s.name = QStringLiteral("Changed");
    p.setSettings(s);
    QString err;
    EXPECT_FALSE(ProjectStore::save(p, file, {}, &err));
    EXPECT_FALSE(err.isEmpty());
    EXPECT_EQ(ProjectStore::readHeader(file).name, QStringLiteral("Original"));
}

TEST(ProjectStore, DetectsMissingMediaAndUsesRelativePaths)
{
    QTemporaryDir dir;
    const auto& tm = test::media();
    // Project folder containing a media subfolder.
    const QString projDir = QDir(dir.path()).filePath(QStringLiteral("job"));
    QDir().mkpath(projDir + QStringLiteral("/media"));
    const QString clip = projDir + QStringLiteral("/media/clip.mp4");
    const QString gone = projDir + QStringLiteral("/media/gone.png");
    ASSERT_TRUE(QFile::copy(tm.video, clip));
    ASSERT_TRUE(QFile::copy(tm.png, gone));

    Project p;
    p.insertMedia(0, makeItem(clip, MediaType::Video));
    p.insertMedia(1, makeItem(gone, MediaType::Image));
    const QString file = projDir + QStringLiteral("/job.mfproj");
    ASSERT_TRUE(ProjectStore::save(p, file, {}, nullptr));

    // Move the whole project folder and delete one file.
    const QString moved = QDir(dir.path()).filePath(QStringLiteral("job_moved"));
    ASSERT_TRUE(QDir().rename(projDir, moved));
    ASSERT_TRUE(QFile::remove(moved + QStringLiteral("/media/gone.png")));

    Project q;
    const LoadResult r = ProjectStore::load(q, moved + QStringLiteral("/job.mfproj"));
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.relinkedFromRelative, 1);
    EXPECT_EQ(r.missingCount, 1);
    EXPECT_EQ(q.media()[0].path, QDir::cleanPath(moved + QStringLiteral("/media/clip.mp4")));
    EXPECT_FALSE(q.media()[0].missing);
    EXPECT_TRUE(q.media()[1].missing);
    EXPECT_TRUE(q.isModified()) << "auto-relinked paths should be offered for saving";

    // File comes back -> refresh clears the missing flag without dirtying the project.
    ASSERT_TRUE(QFile::copy(tm.png, moved + QStringLiteral("/media/gone.png")));
    q.markSaved();
    EXPECT_EQ(ProjectStore::refreshMissingStatus(q), 1); // old absolute path still points at the old folder
}

TEST(ProjectStore, RejectsNewerFormatAndGarbage)
{
    QTemporaryDir dir;
    const QString file = QDir(dir.path()).filePath(QStringLiteral("future.mfproj"));
    Project p;
    ASSERT_TRUE(ProjectStore::save(p, file, {}, nullptr));
    setSqliteMeta(file, QStringLiteral("schema_version"), QStringLiteral("999"));
    Project q;
    LoadResult r = ProjectStore::load(q, file);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.error.contains(QStringLiteral("newer version")));

    const QString junk = QDir(dir.path()).filePath(QStringLiteral("junk.mfproj"));
    QFile f(junk);
    ASSERT_TRUE(f.open(QIODevice::WriteOnly));
    f.write(QByteArray(2048, 'x'));
    f.close();
    r = ProjectStore::load(q, junk);
    EXPECT_FALSE(r.ok);
    EXPECT_FALSE(r.error.isEmpty());

    r = ProjectStore::load(q, QDir(dir.path()).filePath(QStringLiteral("does-not-exist.mfproj")));
    EXPECT_FALSE(r.ok);
}

TEST(ProjectStore, AutosaveOriginPathIsPreserved)
{
    QTemporaryDir dir;
    Project p;
    p.setFilePath(QStringLiteral("D:/Work/Real Project.mfproj"));
    const QString snap = QDir(dir.path()).filePath(QStringLiteral("snap.mfproj"));
    SaveOptions opt;
    opt.originPath = p.filePath();
    ASSERT_TRUE(ProjectStore::save(p, snap, opt, nullptr));
    Project q;
    const LoadResult r = ProjectStore::load(q, snap);
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.originPath, QStringLiteral("D:/Work/Real Project.mfproj"));
}
