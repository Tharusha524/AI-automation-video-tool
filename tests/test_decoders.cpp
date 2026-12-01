#include "AudioDecoder.h"
#include "MediaProbe.h"
#include "Proxy.h"
#include "TestMedia.h"
#include "VideoDecoder.h"
#include "Waveform.h"

#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>

using namespace mf;

namespace {
constexpr Rational kFps{25, 1};
Flicks frameTime(int n) { return time::frameToFlicks(n, kFps); }
const QSize kSmall(64, 64);

double rms(const std::vector<float>& buf, int channel)
{
    double sum = 0;
    const size_t n = buf.size() / 2;
    for (size_t i = 0; i < n; ++i)
        sum += double(buf[2 * i + channel]) * buf[2 * i + channel];
    return n ? std::sqrt(sum / double(n)) : 0.0;
}
} // namespace

TEST(VideoDecoder, FixtureColoursEncodeFrameNumbers)
{
    VideoDecoder d;
    ASSERT_TRUE(d.open(test::media().numbered));
    EXPECT_EQ(d.frameRate(), kFps);
    EXPECT_EQ(test::frameIndexFromColour(d.frameAt(0, kSmall)), 0);
}

TEST(VideoDecoder, RandomAccessIsFrameAccurate)
{
    VideoDecoder d;
    ASSERT_TRUE(d.open(test::media().numbered));
    // Jumps across keyframes (GOP = 25), backwards and forwards.
    const int order[] = {77, 3, 149, 25, 24, 26, 0, 100, 50, 51, 99, 120, 1};
    for (int n : order) {
        EXPECT_EQ(test::frameIndexFromColour(d.frameAt(frameTime(n), kSmall)), n) << "exact frame start " << n;
        EXPECT_EQ(test::frameIndexFromColour(d.frameAt(frameTime(n) + frameTime(1) / 2, kSmall)), n) << "mid " << n;
        if (n > 0)
            EXPECT_EQ(test::frameIndexFromColour(d.frameAt(frameTime(n) - 1, kSmall)), n - 1) << "just before " << n;
    }
    // Past the end: the last frame stays on screen.
    EXPECT_EQ(test::frameIndexFromColour(d.frameAt(frameTime(500), kSmall)), 149);
}

TEST(VideoDecoder, SequentialPlaybackNeverSeeks)
{
    VideoDecoder d;
    ASSERT_TRUE(d.open(test::media().numbered));
    for (int n = 0; n < 150; ++n) {
        Flicks pts = -1;
        ASSERT_EQ(test::frameIndexFromColour(d.frameAt(frameTime(n), kSmall, &pts)), n);
        EXPECT_EQ(pts, frameTime(n));
    }
    EXPECT_LE(d.seekCount(), 1);
    EXPECT_EQ(d.decodedFrames(), 150);
}

TEST(VideoDecoder, Decodes1080pFastEnoughForHalfResPreview)
{
    VideoDecoder d;
    ASSERT_TRUE(d.open(test::media().hd, 4));
    const Rational fps{30, 1};
    QElapsedTimer t;
    t.start();
    const int frames = 120;
    for (int n = 0; n < frames; ++n)
        ASSERT_FALSE(d.frameAt(time::frameToFlicks(n, fps), QSize(960, 540)).isNull());
    const double rate = frames * 1000.0 / std::max<qint64>(1, t.elapsed());
    std::cout << "[ perf ] 1080p H.264 decode + scale to 960x540: " << int(rate) << " fps\n";
    EXPECT_GE(rate, 25.0) << "must keep up with real-time playback at half resolution";
}

TEST(AudioDecoder, ReadsAtAnyPositionAndChannelLayout)
{
    AudioDecoder a;
    ASSERT_TRUE(a.open(test::media().loudWav));
    std::vector<float> buf(4800 * 2);
    a.read(24000, 4800, buf.data()); // 0.5 s .. 0.6 s
    EXPECT_NEAR(rms(buf, 0), 0.5 / std::sqrt(2.0), 0.02) << "left = 0.5 sine";
    EXPECT_LT(rms(buf, 1), 0.001) << "right = silence";

    // Sequential reads continue without seeking.
    const int seeks = a.seekCount();
    for (int i = 1; i <= 5; ++i)
        a.read(24000 + i * 4800, 4800, buf.data());
    EXPECT_EQ(a.seekCount(), seeks);

    // Reading beyond the end yields silence.
    a.read(48000 * 5, 4800, buf.data());
    EXPECT_EQ(rms(buf, 0), 0.0);
}

TEST(AudioDecoder, ResamplesMonoMp3To48kStereo)
{
    AudioDecoder a;
    ASSERT_TRUE(a.open(test::media().mp3)); // 44.1 kHz mono, 1.5 s
    std::vector<float> buf(size_t(48000 * 2) * 2);
    a.read(0, 48000 * 2, buf.data());
    // Find the last non-silent sample: ~1.5 s at 48 kHz.
    int last = 0;
    for (int i = 0; i < 48000 * 2; ++i)
        if (std::abs(buf[2 * i]) > 0.01f)
            last = i;
    EXPECT_NEAR(last / 48000.0, 1.5, 0.06);
    // Mono is copied to both channels.
    EXPECT_NEAR(rms(buf, 0), rms(buf, 1), 0.01);
}

TEST(Waveform, PeaksMatchSignalAndRoundTrip)
{
    auto w = computeWaveform(test::media().loudWav);
    ASSERT_TRUE(w);
    EXPECT_NEAR(w->count(), 2 * WaveformData::kPeaksPerSecond, 2);
    float hi = 0;
    for (int i = 0; i < w->count(); ++i)
        hi = std::max(hi, w->peaks[size_t(2 * i + 1)]);
    EXPECT_NEAR(hi, 0.25f, 0.02f) << "mono mix of 0.5 (left) and 0 (right)";

    QTemporaryDir dir;
    const QString file = QDir(dir.path()).filePath("w.wfm");
    ASSERT_TRUE(saveWaveform(*w, file));
    auto back = loadWaveform(file);
    ASSERT_TRUE(back);
    EXPECT_EQ(back->peaks, w->peaks);
    EXPECT_FALSE(computeWaveform(test::media().png)) << "no audio stream";
}

TEST(Proxy, GeneratesFrameAccurateMjpegCopy)
{
    QTemporaryDir dir;
    const QString target = QDir(dir.path()).filePath("numbered_proxy.mkv");
    double lastProgress = 0;
    const ProxyResult r = generateProxy(test::media().numbered, target, 32, nullptr, [&](double p) { lastProgress = p; });
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.frames, 150);
    EXPECT_DOUBLE_EQ(lastProgress, 1.0);

    const ProbeResult p = probeMedia(target);
    ASSERT_TRUE(p.ok);
    EXPECT_EQ(p.info.videoCodec, QStringLiteral("mjpeg"));
    EXPECT_EQ(p.info.height, 32);

    // Same frame at the same time as the original.
    VideoDecoder d;
    ASSERT_TRUE(d.open(target));
    for (int n : {0, 37, 149, 12})
        EXPECT_EQ(test::frameIndexFromColour(d.frameAt(frameTime(n), kSmall)), n);
}

TEST(Proxy, CancelLeavesNoFile)
{
    QTemporaryDir dir;
    const QString target = QDir(dir.path()).filePath("cancel.mkv");
    std::atomic<bool> cancel{true};
    const ProxyResult r = generateProxy(test::media().hd, target, 540, &cancel);
    EXPECT_FALSE(r.ok);
    EXPECT_FALSE(QFileInfo::exists(target));
    EXPECT_FALSE(QFileInfo::exists(target + ".part"));
}

TEST(Proxy, RecommendationPolicy)
{
    MediaItem m;
    m.type = MediaType::Video;
    m.info.width = 1920;
    m.info.height = 1080;
    m.info.videoCodec = "h264";
    m.info.pixelFormat = "yuv420p";
    EXPECT_FALSE(proxyRecommended(m));
    m.info.width = 3840;
    m.info.height = 2160;
    EXPECT_TRUE(proxyRecommended(m));
    m.info.width = 1920;
    m.info.height = 1080;
    m.info.videoCodec = "hevc";
    EXPECT_TRUE(proxyRecommended(m));
    m.info.videoCodec = "h264";
    m.info.pixelFormat = "yuv420p10le";
    EXPECT_TRUE(proxyRecommended(m));
}
