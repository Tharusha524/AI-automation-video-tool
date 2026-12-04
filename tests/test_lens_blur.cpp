// "Blur the background" like a camera: the lens blur, and the focus map that
// blurs far things more than near ones.
#include "AiService.h"
#include "ImageOps.h"
#include "LensFocus.h"
#include "PortraitMotion.h"
#include "VideoDecoder.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
const QString kDepth = QStringLiteral("D:/devtools/models/depth-anything-v2-small/model.onnx");
const QString kPeople = QStringLiteral("D:/devtools/models/pphumanseg/human_segmentation_pphumanseg_2023mar.onnx");
const QString kPlayer = QStringLiteral("D:/devtools/opencv-4.14.0/opencv/sources/samples/data/messi5.jpg");

QImage dot(int size, int dotSize)
{
    QImage im(size, size, QImage::Format_ARGB32_Premultiplied);
    im.fill(0xFF000000);
    const int c = size / 2;
    for (int y = c - dotSize / 2; y <= c + dotSize / 2; ++y)
        for (int x = c - dotSize / 2; x <= c + dotSize / 2; ++x)
            im.setPixel(x, y, 0xFFFFFFFF);
    return im;
}

int grayAt(const QImage& im, int x, int y) { return qGray(im.pixel(x, y)); }
} // namespace

// A point of light becomes a round disc: even inside, a clear edge (not a
// Gaussian glow that fades from the middle).
TEST(LensBlur, APointBecomesADisc)
{
    QImage lens = dot(101, 5), soft = dot(101, 5);
    img::lensBlur(lens, 9, 0);
    img::blur(soft, 9);
    const int c = 50;
    const int middle = grayAt(lens, c, c), inside = grayAt(lens, c + 6, c), outside = grayAt(lens, c + 13, c);
    std::cout << "[ info ] lens: middle " << middle << ", 6 px " << inside << ", 13 px " << outside << "; gaussian: middle "
              << grayAt(soft, c, c) << ", 6 px " << grayAt(soft, c + 6, c) << std::endl;
    EXPECT_GT(middle, 0);
    EXPECT_NEAR(inside, middle, middle * 0.25 + 1) << "flat inside the disc";
    EXPECT_LE(outside, 1) << "nothing outside the disc";
    EXPECT_EQ(grayAt(lens, c, c + 6), inside) << "round: the same up and across";
    EXPECT_LT(grayAt(soft, c + 6, c), grayAt(soft, c, c) * 0.75) << "(the gaussian fades from the middle)";
}

TEST(LensBlur, BrightLightsGlowMore)
{
    QImage plain = dot(101, 7), bokeh = dot(101, 7);
    img::lensBlur(plain, 9, 0);
    img::lensBlur(bokeh, 9, 100);
    EXPECT_GT(grayAt(bokeh, 53, 50), grayAt(plain, 53, 50) * 2) << "bright spots become bright discs";
    // A mid grey is not changed by the highlights setting.
    QImage grey(64, 64, QImage::Format_ARGB32_Premultiplied), grey2;
    grey.fill(0xFF606060);
    grey2 = grey;
    img::lensBlur(grey, 9, 100);
    EXPECT_EQ(grey.pixel(32, 32), grey2.pixel(32, 32));
}

TEST(LensBlur, EdgesDoNotDarken)
{
    for (double radius : {6.0, 30.0, 80.0}) {
        QImage im(320, 180, QImage::Format_ARGB32_Premultiplied);
        im.fill(0xFFC08040);
        img::lensBlur(im, radius, 50);
        ASSERT_EQ(im.size(), QSize(320, 180));
        for (const QPoint p : {QPoint(0, 0), QPoint(319, 179), QPoint(160, 0), QPoint(160, 90)}) {
            const QRgb v = im.pixel(p);
            EXPECT_NEAR(qRed(v), 0xC0, 2) << radius;
            EXPECT_NEAR(qGreen(v), 0x80, 2) << radius;
            EXPECT_NEAR(qBlue(v), 0x40, 2) << radius;
            EXPECT_EQ(qAlpha(v), 255);
        }
    }
}

TEST(LensBlur, FocusFollowsTheDepth)
{
    const double pivot = 0.8;
    const std::vector<float> f = portrait::focusFromDepth({1.0f, 0.8f, 0.72f, 0.6f, 0.45f, 0.3f, 0.0f}, pivot);
    EXPECT_FLOAT_EQ(f[0], 1) << "in front of the person: sharp";
    EXPECT_FLOAT_EQ(f[1], 1) << "the person: sharp";
    EXPECT_FLOAT_EQ(f[2], 1) << "just behind: still sharp";
    EXPECT_GT(f[3], f[4]);
    EXPECT_GT(f[4], 0);
    EXPECT_FLOAT_EQ(f[5], 0) << "far behind: all blur";
    EXPECT_FLOAT_EQ(f[6], 0);
}

// A real photo: the player is in focus, the crowd far behind is not.
TEST(LensBlur, FocusMapOfAPhoto)
{
    AiService ai;
    if (!QFileInfo::exists(kDepth) || !QFileInfo::exists(kPeople) || !QFileInfo::exists(kPlayer) || !ai.supportsTensors())
        GTEST_SKIP() << "depth / people model, the sample photo or the AI plugin (version 4) not available";
    const QImage photo(kPlayer);
    const QSize size = photo.size().scaled(320, 320, Qt::KeepAspectRatio);
    QElapsedTimer t;
    t.start();
    QString err;
    const QImage map = QtConcurrent::run([&] { return focusMapOf(ai, kDepth, kPeople, photo, size, &err); }).result();
    std::cout << "[ perf ] focus map: " << t.elapsed() << " ms" << std::endl;
    ASSERT_FALSE(map.isNull()) << err.toStdString();
    EXPECT_EQ(map.size(), size);
    // Where the people model sees the player vs. the top of the picture (the crowd).
    QImage person = ai.segmentPeople(kPeople, photo.scaled(size)).convertToFormat(QImage::Format_Grayscale8).scaled(size);
    double onPerson = 0, onCrowd = 0;
    int nPerson = 0, nCrowd = 0;
    for (int y = 0; y < size.height(); ++y)
        for (int x = 0; x < size.width(); ++x) {
            const int v = map.constScanLine(y)[x];
            if (person.constScanLine(y)[x] > 200) {
                onPerson += v;
                ++nPerson;
            } else if (y < size.height() / 5) {
                onCrowd += v;
                ++nCrowd;
            }
        }
    ASSERT_GT(nPerson, 100);
    ASSERT_GT(nCrowd, 100);
    std::cout << "[ info ] focus on the player " << onPerson / nPerson << ", on the crowd " << onCrowd / nCrowd << std::endl;
    EXPECT_GT(onPerson / nPerson, 200);
    EXPECT_LT(onCrowd / nCrowd, 100);
    if (qEnvironmentVariableIsSet("MF_FOCUS_SHOTS"))
        map.save(qEnvironmentVariable("MF_FOCUS_SHOTS") + "/focus-map.png");
}

// A real video (set MF_FOCUS_VIDEO): the focus video, and how long it takes.
TEST(LensBlur, FocusVideo)
{
    const QString file = qEnvironmentVariable("MF_FOCUS_VIDEO");
    AiService ai;
    if (file.isEmpty() || !QFileInfo::exists(file) || !QFileInfo::exists(kDepth) || !ai.supportsTensors())
        GTEST_SKIP() << "set MF_FOCUS_VIDEO to a video (and have the depth model)";
    QTemporaryDir dir;
    const QString out = dir.filePath("focus.mov");
    std::atomic<int> progress{0};
    QElapsedTimer t;
    t.start();
    QFuture<VideoMatteResult> job = QtConcurrent::run([&] {
        return focusMapVideo(ai, kDepth, QFileInfo::exists(kPeople) ? kPeople : QString(), file, out, 320,
                             [&](int p) { progress = p; });
    });
    while (!job.isFinished())
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    const VideoMatteResult r = job.result();
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(progress.load(), 100);
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(out, 1, nullptr));
    std::cout << "[ perf ] focus video: " << r.frames << " maps in " << t.elapsed() / 1000.0 << " s ("
              << t.elapsed() / std::max(1, r.frames) << " ms each) for " << dec.duration() / double(kFlicksPerSecond)
              << " s of video" << std::endl;
    if (qEnvironmentVariableIsSet("MF_FOCUS_SHOTS")) {
        VideoDecoder src;
        ASSERT_TRUE(src.open(file, 2, nullptr));
        const QString shots = qEnvironmentVariable("MF_FOCUS_SHOTS");
        for (double s : {1.0, 4.0, 7.0}) {
            dec.frameAt(time::fromSeconds(s), QSize(320, 320)).save(QStringLiteral("%1/video-focus-%2.png").arg(shots).arg(s));
            src.frameAt(time::fromSeconds(s), QSize(320, 320)).save(QStringLiteral("%1/video-frame-%2.png").arg(shots).arg(s));
        }
    }
}
