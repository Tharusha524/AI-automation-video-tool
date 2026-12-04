// "Animate this picture": the LivePortrait math, and a real animation.
#include "AiService.h"
#include "FaceMarkDialog.h"
#include "PortraitAnimator.h"
#include "PortraitMotion.h"
#include "VideoDecoder.h"

#include <QDir>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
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
const QString kPlace = QStringLiteral("D:/devtools/opencv-4.14.0/opencv/sources/samples/data/building.jpg");
const QString kDepth = QStringLiteral("D:/devtools/models/depth-anything-v2-small/model.onnx");

// Runs animatePortrait on a worker thread (as the app does; the UI stays responsive).
VideoMatteResult animate(AiService& ai, const QString& image, const PortraitOptions& o, const QString& out, int* last = nullptr)
{
    std::atomic<int> progress{0};
    QFuture<VideoMatteResult> job = QtConcurrent::run([&] {
        return animatePortrait(ai, kLivePortrait, kYunet, image, o, out, [&](int p) { progress = p; });
    });
    while (!job.isFinished()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(20);
    }
    if (last)
        *last = progress;
    return job.result();
}

// Mean grey-level difference of two pictures inside `area`.
double diff(const QImage& a, const QImage& b, QRect area)
{
    double d = 0;
    for (int y = area.top(); y <= area.bottom(); ++y)
        for (int x = area.left(); x <= area.right(); ++x)
            d += std::abs(qGray(a.pixel(x, y)) - qGray(b.pixel(x, y)));
    return d / (area.width() * area.height());
}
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

// A real face, one second: it moves (and, with the depth model, the background too).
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
    const bool depth = QFileInfo::exists(kDepth); // the background moves too
    if (depth)
        o.depthModel = kDepth;
    QElapsedTimer t;
    t.start();
    int last = 0;
    const VideoMatteResult r = animate(ai, kFace, o, out, &last);
    std::cout << "[ perf ] 1 s animation (" << r.frames << " frames): " << t.elapsed() / 1000.0 << " s" << std::endl;
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.frames, 8) << "without a voice: 8 faces a second are made";
    EXPECT_EQ(last, 99);
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(out, 1));
    EXPECT_NEAR(dec.frameRate().toDouble(), 24, 0.01) << "8 made + 16 mixed in between";
    // The start, and a quarter second in (the head turned most).
    const QImage a = dec.frameAt(0, QSize(4000, 4000)), b = dec.frameAt(kFlicksPerSecond / 4, QSize(4000, 4000));
    ASSERT_FALSE(a.isNull());
    ASSERT_EQ(a.size(), QSize(512, 512));
    const double face = diff(a, b, QRect(240, 230, 100, 130)), corner = diff(a, b, QRect(0, 0, 60, 60));
    std::cout << "[ info ] change in the face " << face << ", in the corner " << corner << std::endl;
    EXPECT_GT(face, 2) << "the face moves";
    if (depth)
        EXPECT_GT(corner, 1.0) << "the background moves too";
    else
        EXPECT_LT(corner, 1.5) << "the rest of the picture stays";
}

// Without a voice the face makes a short loop that plays again and again
// (a few made faces for a long clip); with a voice it is made all along.
// (A low rate keeps the test short.)
TEST(Portrait, TheFaceLoopsUnlessItTalks)
{
    AiService ai;
    if (!QFileInfo::exists(kLivePortrait + "/warping_spade.onnx") || !QFileInfo::exists(kYunet) || !QFileInfo::exists(kFace) ||
        !ai.supportsTensors())
        GTEST_SKIP() << "LivePortrait / YuNet / the AI plugin (version 4) not available";
    QTemporaryDir dir;
    PortraitOptions o;
    o.seconds = 8;
    o.fps = 3; // written at 6 a second
    o.longSide = 256;
    const QString out = dir.filePath("loop.mov");
    const VideoMatteResult r = animate(ai, kFace, o, out);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.frames, 8) << "two 4 s loops at 2 faces a second: 8 made faces for 8 s";
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(out, 1));
    EXPECT_NEAR(dec.duration() / double(kFlicksPerSecond), 8, 0.2);
    const QSize big(4000, 4000);
    const QImage a = dec.frameAt(kFlicksPerSecond, big), again = dec.frameAt(5 * kFlicksPerSecond, big),
                 other = dec.frameAt(2 * kFlicksPerSecond, big);
    const QRect face(a.width() * 45 / 100, a.height() * 45 / 100, a.width() / 5, a.height() / 4);
    std::cout << "[ info ] 1 s vs 5 s: " << diff(a, again, face) << ", 1 s vs 2 s: " << diff(a, other, face) << std::endl;
    EXPECT_LT(diff(a, again, face), 0.5) << "the loop plays again";
    EXPECT_GT(diff(a, other, face), 1.0) << "within the loop it moves";

    // A voice: the face is made for every frame (the mouth follows it).
    const QString voice = dir.filePath("voice.wav");
    {
        const int rate = 16000, n = rate * 2;
        QByteArray pcm(n * 2, 0);
        auto* v = reinterpret_cast<qint16*>(pcm.data());
        for (int i = 0; i < n; ++i) // "syllables": a tone switched on and off 4 times a second
            v[i] = qint16(((i / (rate / 8)) % 2 ? 0.0 : 9000.0) * std::sin(i * 2 * 3.14159265 * 220 / rate));
        QFile f(voice);
        ASSERT_TRUE(f.open(QIODevice::WriteOnly));
        auto u32 = [&](quint32 x) { f.write(reinterpret_cast<const char*>(&x), 4); };
        auto u16 = [&](quint16 x) { f.write(reinterpret_cast<const char*>(&x), 2); };
        f.write("RIFF");
        u32(36 + pcm.size());
        f.write("WAVEfmt ");
        u32(16);
        u16(1);
        u16(1);
        u32(rate);
        u32(rate * 2);
        u16(2);
        u16(16);
        f.write("data");
        u32(pcm.size());
        f.write(pcm);
    }
    o.voicePath = voice;
    const VideoMatteResult talk = animate(ai, kFace, o, dir.filePath("talk.mov"));
    ASSERT_TRUE(talk.ok) << talk.error.toStdString();
    EXPECT_EQ(talk.frames, 6) << "2 s of voice at 3 faces a second, no loop";
}

TEST(Portrait, BackgroundDriftMath)
{
    // A marked face -> eyes above the mouth, inside the box.
    const QVector<QPointF> p = pointsInBox(QRectF(100, 100, 200, 250));
    ASSERT_EQ(p.size(), 5);
    EXPECT_LT(p[0].x(), p[1].x());
    EXPECT_LT(p[0].y(), p[3].y());
    EXPECT_TRUE(QRectF(100, 100, 200, 250).contains(p[2]));
    EXPECT_TRUE(FaceMarkDialog::boxFromDrag({300, 300}, {100, 50}, QSize(400, 400)) == QRectF(100, 50, 200, 250));
    EXPECT_TRUE(FaceMarkDialog::boxFromDrag({10, 10}, {20, 15}, QSize(400, 400)).isEmpty()) << "a click is not a face";
    EXPECT_EQ(FaceMarkDialog::boxFromDrag({350, 350}, {500, 500}, QSize(400, 400)).bottomRight(), QPointF(400, 400));

    // Depth: 0 (far) .. 1 (near), at the picture's size; near things grow a little.
    std::vector<float> raw(20 * 10, 1.0f);
    for (int y = 3; y < 8; ++y)
        for (int x = 8; x < 12; ++x)
            raw[size_t(y) * 20 + x] = 9.0f; // something near, in the middle
    const std::vector<float> d = smoothDepth(raw, 20, 10, QSize(200, 100));
    ASSERT_EQ(d.size(), size_t(200 * 100));
    EXPECT_GT(d[50 * 200 + 100], 0.7f) << "the near thing";
    EXPECT_LT(d[5 * 200 + 5], 0.1f) << "the far corner";
    EXPECT_NEAR(pivotDepth(d, QSize(200, 100), QRectF(90, 40, 20, 20)), d[50 * 200 + 100], 0.05);

    // The camera loops, and starts still.
    const Drift d0 = drift(0, 6, Liveliness::Gentle), d6 = drift(6, 6, Liveliness::Gentle);
    EXPECT_NEAR(d0.dx, 0, 1e-12);
    EXPECT_NEAR(d0.zoom, 1, 1e-12);
    EXPECT_NEAR(d6.dx, d0.dx, 1e-9);
    EXPECT_NEAR(d6.dy, d0.dy, 1e-9);
    EXPECT_GT(std::abs(drift(1.5, 6, Liveliness::Gentle).dx), 0.01);
    EXPECT_GT(std::abs(drift(1.5, 6, Liveliness::Lively).dx), std::abs(drift(1.5, 6, Liveliness::Gentle).dx));

    // Far things move, the subject (at the pivot) stays.
    QImage stripes(200, 100, QImage::Format_RGB32);
    for (int y = 0; y < 100; ++y)
        for (int x = 0; x < 200; ++x)
            stripes.setPixel(x, y, (x / 4) % 2 ? qRgb(255, 255, 255) : qRgb(0, 0, 0));
    Drift moved;
    moved.dx = 0.02; // 4 px
    const QImage out = applyDrift(stripes, d, d[50 * 200 + 100], moved);
    EXPECT_GT(diff(stripes, out, QRect(10, 10, 40, 20)), 100) << "the far part moved by a stripe";
    EXPECT_LT(diff(stripes, out, QRect(95, 45, 10, 10)), 5) << "the near middle stayed";
}

// A picture with no face: only the background moves (quick).
TEST(Portrait, OnlyTheBackgroundMoves)
{
    AiService ai;
    if (!QFileInfo::exists(kDepth) || !QFileInfo::exists(kPlace) || !ai.supportsTensors())
        GTEST_SKIP() << "the depth model or the AI plugin (version 4) is not available";
    QTemporaryDir dir;
    const QString out = dir.filePath("place.mov");
    PortraitOptions o;
    o.seconds = 2;
    o.faceNeeded = false;
    o.depthModel = kDepth;
    QElapsedTimer t;
    t.start();
    const VideoMatteResult r = animate(ai, kPlace, o, out);
    std::cout << "[ perf ] 2 s of moving background: " << t.elapsed() / 1000.0 << " s" << std::endl;
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_FALSE(r.note.isEmpty()) << "says that only the background moves";
    EXPECT_EQ(r.frames, 48);
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(out, 1));
    const QImage a = dec.frameAt(0, QSize(4000, 4000)), b = dec.frameAt(kFlicksPerSecond / 2, QSize(4000, 4000));
    ASSERT_FALSE(a.isNull());
    const double moved = diff(a, b, QRect(0, 0, a.width(), a.height()));
    std::cout << "[ info ] change after 0.5 s: " << moved << std::endl;
    EXPECT_GT(moved, 1.5) << "the picture moves";
    // Without the depth model there is nothing to do.
    o.depthModel.clear();
    EXPECT_FALSE(animate(ai, kPlace, o, dir.filePath("none.mov")).ok);
}

// A drawn face that YuNet does not find, marked by hand.
TEST(Portrait, AnimatesAMarkedDrawnFace)
{
    AiService ai;
    if (!QFileInfo::exists(kLivePortrait + "/warping_spade.onnx") || !QFileInfo::exists(kYunet) || !ai.supportsTensors())
        GTEST_SKIP() << "LivePortrait / YuNet / the AI plugin (version 4) not available";
    QTemporaryDir dir;
    QImage drawn(512, 512, QImage::Format_RGB32);
    drawn.fill(QColor(150, 200, 240));
    {
        QPainter p(&drawn);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(90, 60, 40)); // hair
        p.drawEllipse(QRectF(130, 110, 252, 230));
        p.setBrush(QColor(250, 215, 180)); // face
        p.drawEllipse(QRectF(150, 150, 212, 270));
        for (int x : {210, 302}) {
            p.setBrush(Qt::white);
            p.drawEllipse(QPointF(x, 260), 22, 15);
            p.setBrush(QColor(60, 40, 20));
            p.drawEllipse(QPointF(x, 262), 9, 9);
        }
        p.setPen(QPen(QColor(90, 60, 40), 5, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(190, 230), QPointF(232, 226));
        p.drawLine(QPointF(280, 226), QPointF(322, 230));
        p.setPen(QPen(QColor(200, 150, 120), 3));
        p.drawLine(QPointF(256, 280), QPointF(248, 320));
        p.setPen(QPen(QColor(200, 60, 70), 6, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(216, 330, 80, 36), 200 * 16, 140 * 16);
    }
    const QString picture = dir.filePath("drawn.png");
    ASSERT_TRUE(drawn.save(picture));
    std::cout << "[ info ] faces YuNet finds in the drawing: " << ai.detectFaces(kYunet, drawn).size() << std::endl;
    PortraitOptions o;
    o.seconds = 1;
    o.faceBox = QRectF(150, 160, 212, 260);
    const QString out = dir.filePath("drawn.mov");
    QElapsedTimer t;
    t.start();
    const VideoMatteResult r = animate(ai, picture, o, out);
    std::cout << "[ perf ] 1 s of a marked face: " << t.elapsed() / 1000.0 << " s" << std::endl;
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(out, 1));
    const QImage a = dec.frameAt(0, QSize(4000, 4000)), b = dec.frameAt(kFlicksPerSecond / 4, QSize(4000, 4000));
    if (const QString shots = qEnvironmentVariable("MF_PORTRAIT_SHOTS"); !shots.isEmpty()) {
        a.save(QDir(shots).filePath("drawn-start.png"));
        b.save(QDir(shots).filePath("drawn-quarter.png"));
    }
    const double face = diff(a, b, QRect(180, 220, 150, 160)), corner = diff(a, b, QRect(0, 0, 60, 60));
    std::cout << "[ info ] change in the face " << face << ", in the corner " << corner << std::endl;
    EXPECT_GT(face, 1) << "the face moves";
    EXPECT_LT(corner, 1.5) << "the rest stays";
}
