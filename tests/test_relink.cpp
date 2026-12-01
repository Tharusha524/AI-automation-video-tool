#include "MediaRelinker.h"
#include "TestMedia.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace mf;

TEST(MediaRelinker, FindsByNameAndSize)
{
    QTemporaryDir dir;
    const auto& tm = test::media();
    QDir().mkpath(dir.path() + QStringLiteral("/a/b"));
    QDir().mkpath(dir.path() + QStringLiteral("/decoy"));
    const QString real = dir.path() + QStringLiteral("/a/b/Clip.MP4");
    ASSERT_TRUE(QFile::copy(tm.video, real));
    // Same name, different content/size: must not be chosen.
    ASSERT_TRUE(QFile::copy(tm.ntscVideo, dir.path() + QStringLiteral("/decoy/clip.mp4")));

    MediaItem missing;
    missing.id = QStringLiteral("m1");
    missing.path = QStringLiteral("E:/old place/clip.mp4");
    missing.fileSize = QFileInfo(tm.video).size();
    missing.missing = true;

    MediaItem unknown;
    unknown.id = QStringLiteral("m2");
    unknown.path = QStringLiteral("E:/old place/nowhere.png");
    unknown.missing = true;

    const auto found = findRelinkCandidates({missing, unknown}, dir.path());
    ASSERT_EQ(found.size(), 1);
    EXPECT_EQ(found.value(QStringLiteral("m1")), QDir::cleanPath(real));
    EXPECT_FALSE(found.contains(QStringLiteral("m2")));
}
