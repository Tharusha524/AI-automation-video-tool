#include "MediaImporter.h"
#include "MediaProbe.h"
#include "TestMedia.h"
#include "ThumbnailCache.h"
#include "Thumbnailer.h"

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>

#include <gtest/gtest.h>

using namespace mf;

TEST(MediaProbe, VideoWithAudio)
{
    const ProbeResult r = probeMedia(test::media().video);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.type, MediaType::Video);
    EXPECT_EQ(r.info.width, 320);
    EXPECT_EQ(r.info.height, 240);
    EXPECT_EQ(r.info.frameRate, (Rational{25, 1}));
    EXPECT_NEAR(time::toSeconds(r.info.duration), 2.0, 0.1);
    EXPECT_EQ(r.info.videoCodec, QStringLiteral("h264"));
    EXPECT_TRUE(r.info.hasAudio);
    EXPECT_EQ(r.info.audioCodec, QStringLiteral("aac"));
    EXPECT_EQ(r.info.sampleRate, 48000);
}

TEST(MediaProbe, NtscRateAndVertical)
{
    ProbeResult r = probeMedia(test::media().ntscVideo);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.info.frameRate, (Rational{30000, 1001}));
    EXPECT_FALSE(r.info.hasAudio);

    r = probeMedia(test::media().vertical);
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.info.width, 180);
    EXPECT_EQ(r.info.height, 320);
}

TEST(MediaProbe, AudioImageSvg)
{
    ProbeResult r = probeMedia(test::media().wav);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.type, MediaType::Audio);
    EXPECT_EQ(r.info.channels, 2);
    EXPECT_NEAR(time::toSeconds(r.info.duration), 1.5, 0.05);

    r = probeMedia(test::media().mp3);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.type, MediaType::Audio);
    EXPECT_EQ(r.info.sampleRate, 44100);

    r = probeMedia(test::media().png);
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.type, MediaType::Image);
    EXPECT_EQ(r.info.width, 640);
    EXPECT_EQ(r.info.height, 360);

    r = probeMedia(test::media().svg);
    ASSERT_TRUE(r.ok);
    EXPECT_EQ(r.type, MediaType::Vector);
    EXPECT_EQ(r.info.width, 400);
}

TEST(MediaProbe, UnicodePathWorks)
{
    const ProbeResult r = probeMedia(test::media().unicode);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.type, MediaType::Video);
}

TEST(MediaProbe, CorruptAndMissingFilesFailCleanly)
{
    ProbeResult r = probeMedia(test::media().corrupt);
    EXPECT_FALSE(r.ok);
    EXPECT_FALSE(r.error.isEmpty());
    r = probeMedia(QStringLiteral("D:/definitely/not/here.mp4"));
    EXPECT_FALSE(r.ok);
}

TEST(Thumbnailer, VideoFrameRespectsSizeAndAspect)
{
    QString err;
    const QImage img = decodeVideoFrame(test::media().video, time::fromSeconds(1.0), QSize(160, 160), &err);
    ASSERT_FALSE(img.isNull()) << err.toStdString();
    EXPECT_EQ(img.width(), 160);
    EXPECT_EQ(img.height(), 120);

    const QImage v = decodeVideoFrame(test::media().vertical, 0, QSize(384, 216), &err);
    ASSERT_FALSE(v.isNull()) << err.toStdString();
    EXPECT_LE(v.height(), 216);
    EXPECT_LT(v.width(), v.height());
}

TEST(Thumbnailer, SeekingPastEndStillReturnsAFrame)
{
    QString err;
    const QImage img = decodeVideoFrame(test::media().video, time::fromSeconds(60.0), QSize(64, 64), &err);
    EXPECT_FALSE(img.isNull()) << err.toStdString();
}

TEST(ThumbnailCache, CreatesDiskFileAndReuses)
{
    QTemporaryDir dir;
    ThumbnailCache cache(dir.path());
    ImportOutcome o = MediaImporter::importOne(test::media().video, nullptr);
    ASSERT_TRUE(o.error.isEmpty());
    EXPECT_TRUE(cache.cached(o.item).isNull());

    const QImage img = cache.getOrCreate(o.item);
    ASSERT_FALSE(img.isNull());
    EXPECT_TRUE(QFileInfo::exists(cache.filePathFor(o.item)));
    EXPECT_GT(cache.diskUsageBytes(), 0);

    cache.clearMemory();
    EXPECT_FALSE(cache.cached(o.item).isNull()) << "should load from disk";

    // A changed file (different size) gets a different cache key.
    MediaItem changed = o.item;
    changed.fileSize += 1;
    EXPECT_NE(ThumbnailCache::keyFor(changed), ThumbnailCache::keyFor(o.item));

    EXPECT_GT(cache.clearDisk(), 0);
    EXPECT_EQ(cache.diskUsageBytes(), 0);
}

TEST(ThumbnailCache, AsyncRequestSignalsWhenReady)
{
    QTemporaryDir dir;
    ThumbnailCache cache(dir.path());
    ImportOutcome o = MediaImporter::importOne(test::media().svg, nullptr);
    ASSERT_TRUE(o.error.isEmpty());
    QSignalSpy spy(&cache, &ThumbnailCache::thumbnailReady);
    cache.requestAsync(o.item);
    cache.requestAsync(o.item); // duplicate request is ignored
    ASSERT_TRUE(spy.wait(10000));
    EXPECT_EQ(spy.first().first().toString(), o.item.id);
    EXPECT_FALSE(cache.cached(o.item).isNull());
}

TEST(MediaImporter, ExpandsFoldersAndFiltersUnsupported)
{
    const auto& m = test::media();
    QStringList unsupported;
    const QStringList files = MediaImporter::expandPaths({m.dir, m.textFile}, &unsupported);
    EXPECT_TRUE(files.contains(normalizedMediaPath(m.video)));
    EXPECT_TRUE(files.contains(normalizedMediaPath(m.svg)));
    EXPECT_FALSE(files.contains(normalizedMediaPath(m.textFile)));
    EXPECT_EQ(unsupported, QStringList{QStringLiteral("notes.txt")});
}

TEST(MediaImporter, BatchReportsImportedFailedAndSkipped)
{
    QTemporaryDir dir;
    const auto& m = test::media();
    ThumbnailCache cache(dir.path());
    MediaImporter importer(&cache);
    QSignalSpy spy(&importer, &MediaImporter::batchFinished);

    QSet<QString> existing{mediaPathKey(m.png)}; // already in the project
    importer.import({m.video, m.wav, m.png, m.corrupt, m.textFile, m.video /*dup*/}, existing);
    ASSERT_TRUE(spy.wait(30000));
    const auto result = spy.first().first().value<ImportBatchResult>();
    EXPECT_EQ(result.imported.size(), 2); // video + wav
    EXPECT_EQ(result.failed.size(), 1);   // corrupt
    EXPECT_EQ(result.skipped.size(), 3);  // png (existing), txt, duplicate video
    for (const MediaItem& it : result.imported) {
        EXPECT_FALSE(it.id.isEmpty());
        EXPECT_FALSE(cache.cached(it).isNull()) << "thumbnail made during import";
    }
    EXPECT_FALSE(importer.isBusy());
}

TEST(MediaImporter, CancelStopsBatch)
{
    QTemporaryDir dir;
    ThumbnailCache cache(dir.path());
    MediaImporter importer(&cache);
    importer.setThreadCount(1);
    const QStringList bulk = test::makeBulkSet(QDir(dir.path()).filePath(QStringLiteral("bulk")), 30);
    QSignalSpy spy(&importer, &MediaImporter::batchFinished);
    importer.import(bulk, {});
    importer.cancel();
    ASSERT_TRUE(spy.wait(30000));
    EXPECT_TRUE(spy.first().first().value<ImportBatchResult>().canceled);
}
