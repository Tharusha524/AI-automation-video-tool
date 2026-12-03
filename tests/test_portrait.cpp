// "Animate this picture": the LivePortrait math, and a real animation.
#include "AiService.h"
#include "PortraitAnimator.h"
#include "PortraitMotion.h"
#include "VideoDecoder.h"

#include <QDir>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QFileInfo>
#include <QThread>
#include <QtConcurrent/QtConcurrentRun>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <cmath>
#include <iostream>

using namespace mf;
using namespace mf::portrait;

namespace {
const QString kLivePortrait = QStringLiteral("D:/devtools/models/liveportrait");
const QString kYunet = QStringLiteral("D:/devtools/models/yunet/face_detection_yunet_2023mar.onnx");
const QString kFace = QStringLiteral("D:/devtools/opencv-4.14.0/opencv/sources/samples/data/lena.jpg");
} // namespace

TEST(Portrait, CropsLikeLivePortrait)
{
    // A level face: eyes at y=100, mouth at y=160 -> no rotation; the crop
    // is centred on the points, `scale` times their spread, moved by vy.
    const QVector<QPointF> five{{80, 100}, {120, 100}, {100, 130}, {85, 160}, {115, 160}};
    const FaceCrop c = cropFromLandmarks(five, 2.0, 0, -0.1);
    EXPECT_NEAR(c.angle, 0, 1e-9);
    EXPECT_NEAR(c.size, 60 * 2.0, 1e-9); // the spread: max(40 wide, 60 tall)
    EXPECT_NEAR(c.center.x(), 100, 1e-9);
    EXPECT_NEAR(c.center.y(), 130 - 0.1 * 120, 1e-9);
    const QTransform t = c.toCrop(240);
    EXPECT_NEAR(t.map(c.center).x(), 120, 1e-6) << "the centre goes to the crop's middle";
    EXPECT_NEAR(t.map(c.center).y(), 120, 1e-6);
    EXPECT_NEAR(t.map(QPointF(160, 118)).x(), 240, 1e-6) << "half the size to the right -> the right edge";
    // A face turned 90 degrees (lying on its side): the crop turns with it.
    QVector<QPointF> side;
    for (const QPointF& p : five)
        side << QPointF(200 - p.y(), p.x());
    EXPECT_NEAR(std::abs(cropFromLandmarks(side, 2.0).angle), 1.5707963267948966, 1e-9);
}

TEST(Portrait, HeadAndKeypoints)
{
    float flat[66];
    std::fill(std::begin(flat), std::end(flat), 0.f);
    EXPECT_NEAR(headDegrees(flat), 0, 1e-9) << "even bins: straight ahead";
    flat[40] = 50;
    EXPECT_NEAR(headDegrees(flat), 40 * 3 - 97.5, 1e-6);
    const Mat3 r = rotation(0, 90, 0);
    // kp @ R: the x axis turns to z (yaw).
    EXPECT_NEAR(r[0], 0, 1e-9);
    EXPECT_NEAR(r[2], -1, 1e-9);
    Keypoints k;
    k.kp[0] = 1;
    k.scale = 2;
    k.t = {0.5f, 0.25f, 9.f};
    const auto x = transform(k, 0, 0, 0);
    EXPECT_FLOAT_EQ(x[0], 2.5f);  // (1 * 2) + tx
    EXPECT_FLOAT_EQ(x[1], 0.25f); // ty
    EXPECT_FLOAT_EQ(x[2], 0.f);   // tz is not used
}

TEST(Portrait, MotionLoopsAndBlinks)
{
    const QVector<Pose> p = motion(72, 12, Liveliness::Gentle, 0.4);
    ASSERT_EQ(p.size(), 72);
    EXPECT_NEAR(p[0].yaw, 0, 1e-9);
    EXPECT_NEAR(p[0].pitch, 0, 1e-9);
    // The next frame after the last is the first again: a small step back.
    EXPECT_LT(std::abs(p.last().yaw - p[0].yaw), 1.5);
    double most = 0;
    int blinking = 0;
    for (const Pose& q : p) {
        most = std::max(most, std::abs(q.yaw));
        blinking += q.eye >= 0;
        EXPECT_LT(q.mouth, 0) << "no voice: the mouth is left alone";
        if (q.eye >= 0)
            EXPECT_LE(q.eye, 0.4 + 1e-9);
    }
    EXPECT_GT(most, 3);
    EXPECT_LE(most, 5 + 1e-9);
    EXPECT_GE(blinking, 2) << "a few blinks in 6 s";
    EXPECT_LE(blinking, 12);
    EXPECT_GT(std::abs(motion(72, 12, Liveliness::Lively, 0.4)[9].yaw), std::abs(p[9].yaw));
    // With a voice the mouth follows it.
    QVector<double> loud(72, 0.0);
    for (int i = 20; i < 40; ++i)
        loud[i] = 1;
    const QVector<Pose> t = motion(72, 12, Liveliness::Gentle, 0.4, loud);
    EXPECT_GT(t[30].mouth, t[10].mouth + 0.2);
}

// A real face, one second: it moves, and the picture around it stays.
TEST(Portrait, AnimatesARealFace)
{
    AiService ai;
    if (!QFileInfo::exists(kLivePortrait + "/warping_spade.onnx") || !QFileInfo::exists(kYunet) || !QFileInfo::exists(kFace) ||
        !ai.supportsTensors())
        GTEST_SKIP() << "LivePortrait / YuNet / the AI plugin (version 4) not available";
    QTemporaryDir dir;
    const QString out = dir.filePath("face.mov");
    PortraitOptions o;
    o.seconds = 1;
    QElapsedTimer t;
    t.start();
    std::atomic<int> last{0};
    // On a worker thread, as in the app (the UI stays responsive).
    QFuture<VideoMatteResult> job = QtConcurrent::run(
        [&] { return animatePortrait(ai, kLivePortrait, kYunet, kFace, o, out, [&](int p) { last = p; }); });
    while (!job.isFinished()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(20);
    }
    const VideoMatteResult r = job.result();
    std::cout << "[ perf ] 1 s animation (" << r.frames << " frames): " << t.elapsed() / 1000.0 << " s" << std::endl;
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.frames, 12);
    EXPECT_EQ(last.load(), 99);
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(out, 1));
    EXPECT_NEAR(dec.frameRate().toDouble(), 24, 0.01) << "12 made + 12 in between";
    // The start, and a quarter second in (the head turned most).
    const QImage a = dec.frameAt(0, QSize(4000, 4000)), b = dec.frameAt(kFlicksPerSecond / 4, QSize(4000, 4000));
    ASSERT_FALSE(a.isNull());
    ASSERT_EQ(a.size(), QSize(512, 512));
    auto diff = [&](QRect area) {
        double d = 0;
        for (int y = area.top(); y <= area.bottom(); ++y)
            for (int x = area.left(); x <= area.right(); ++x)
                d += std::abs(qGray(a.pixel(x, y)) - qGray(b.pixel(x, y)));
        return d / (area.width() * area.height());
    };
    const double face = diff(QRect(240, 230, 100, 130)), corner = diff(QRect(0, 0, 60, 60));
    std::cout << "[ info ] change in the face " << face << ", in the corner " << corner << std::endl;
    EXPECT_GT(face, 2) << "the face moves";
    EXPECT_LT(corner, 1.5) << "the rest of the picture stays";
}
