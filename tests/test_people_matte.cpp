// Fast people cut-out (PP-HumanSeg + edge refinement + steady edges),
// compared with OpenCV's reference and with U²-Net.
#include "AiService.h"
#include "FrameWriter.h"
#include "VideoDecoder.h"
#include "VideoMatte.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QTemporaryDir>

#include <gtest/gtest.h>

#include <iostream>
#include <random>

using namespace mf;

namespace {
const QString kSeg = QStringLiteral("D:/devtools/models/pphumanseg/human_segmentation_pphumanseg_2023mar.onnx");
const QString kU2 = QStringLiteral("D:/devtools/models/u2net/model.onnx");
const QString kSamples = QStringLiteral("D:/devtools/opencv-4.14.0/opencv/sources/samples/data/");

double maskIou(const QImage& a, const QImage& b)
{
    const QImage x = a.convertToFormat(QImage::Format_Grayscale8), y = b.convertToFormat(QImage::Format_Grayscale8);
    long inter = 0, uni = 0;
    for (int r = 0; r < x.height(); ++r)
        for (int c = 0; c < x.width(); ++c) {
            const bool p = x.constScanLine(r)[c] > 127, q = y.constScanLine(r)[c] > 127;
            inter += p && q;
            uni += p || q;
        }
    return uni ? double(inter) / double(uni) : 1.0;
}

// Mean change of the matte between frames (0..255) of a still scene.
double flicker(const QString& mov, int frames)
{
    VideoDecoder dec;
    if (!dec.open(mov, 1))
        return -1;
    QImage prev;
    double sum = 0;
    int n = 0;
    for (int i = 0; i < frames; ++i) {
        const QImage f = dec.frameAt(Flicks(i) * kFlicksPerSecond / 10, QSize(4000, 4000)).convertToFormat(QImage::Format_ARGB32);
        if (!prev.isNull())
            for (int y = 0; y < f.height(); ++y) {
                const QRgb* a = reinterpret_cast<const QRgb*>(f.constScanLine(y));
                const QRgb* b = reinterpret_cast<const QRgb*>(prev.constScanLine(y));
                for (int x = 0; x < f.width(); ++x) {
                    sum += std::abs(qAlpha(a[x]) - qAlpha(b[x]));
                    ++n;
                }
            }
        prev = f;
    }
    return n ? sum / n : 0;
}
} // namespace

TEST(PeopleMatte, MatchesOpenCvAndRefinesEdges)
{
    AiService ai;
    if (!ai.supportsClip() || !QFileInfo::exists(kSeg))
        GTEST_SKIP() << "AI plugin or people model not available";
    for (const char* name : {"lena", "basketball1"}) {
        const QString file = kSamples + (QString::fromLatin1(name) == "lena" ? "lena.jpg" : "basketball1.png");
        const QImage img(file), ref(QFileInfo(kSeg).dir().filePath(QStringLiteral("ref_%1.png").arg(name)));
        ASSERT_FALSE(img.isNull());
        ASSERT_FALSE(ref.isNull());
        QString err;
        const QImage alpha = ai.segmentPeople(kSeg, img, &err);
        ASSERT_FALSE(alpha.isNull()) << err.toStdString();
        ASSERT_EQ(alpha.size(), img.size());
        const double iou = maskIou(alpha, ref);
        std::cout << "[ info ] " << name << ": IoU with OpenCV's mask " << iou << std::endl;
        // (The edges are refined on the full picture, so they differ a little from the blocky reference.)
        EXPECT_GT(iou, 0.85) << name;
    }
    // Speed: 1080p frame, this model vs U²-Net.
    const QImage hd = QImage(kSamples + "basketball1.png").scaled(1920, 1080);
    ai.segmentPeople(kSeg, hd);
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < 5; ++i)
        ai.segmentPeople(kSeg, hd);
    const double fast = t.elapsed() / 5.0;
    double slow = -1;
    if (QFileInfo::exists(kU2)) {
        ai.removeBackground(kU2, hd);
        t.restart();
        for (int i = 0; i < 2; ++i)
            ai.removeBackground(kU2, hd);
        slow = t.elapsed() / 2.0;
    }
    std::cout << "[ perf ] 1080p frame: people model " << fast << " ms, U2-Net " << slow << " ms" << std::endl;
    if (slow > 0)
        EXPECT_LT(fast * 3, slow) << "much faster than U2-Net";
}

TEST(PeopleMatte, VideoIsFasterAndSteadierThanU2Net)
{
    AiService ai;
    if (!ai.supportsClip() || !QFileInfo::exists(kSeg) || !QFileInfo::exists(kU2))
        GTEST_SKIP() << "AI plugin or models not available";
    // A still scene with people and camera noise (each frame slightly different).
    QTemporaryDir dir;
    const QString src = QDir(dir.path()).filePath("people.mov");
    {
        const QImage base = QImage(kSamples + "basketball1.png").convertToFormat(QImage::Format_RGB32);
        FrameWriter w;
        QString err;
        ASSERT_TRUE(w.open(src, base.size(), {10, 1}, false, &err)) << err.toStdString();
        std::mt19937 rng(3);
        std::normal_distribution<float> noise(0.0f, 4.0f);
        for (int i = 0; i < 20; ++i) {
            QImage f = base.copy();
            for (int y = 0; y < f.height(); ++y) {
                QRgb* row = reinterpret_cast<QRgb*>(f.scanLine(y));
                for (int x = 0; x < f.width(); ++x) {
                    const int n = int(noise(rng));
                    row[x] = qRgb(std::clamp(qRed(row[x]) + n, 0, 255), std::clamp(qGreen(row[x]) + n, 0, 255),
                                  std::clamp(qBlue(row[x]) + n, 0, 255));
                }
            }
            ASSERT_TRUE(w.write(f, &err));
        }
        ASSERT_TRUE(w.finish(&err));
    }
    const QString outPeople = QDir(dir.path()).filePath("people_cut.mov"), outU2 = QDir(dir.path()).filePath("u2_cut.mov");
    QElapsedTimer t;
    t.start();
    VideoMatteResult r = matteVideo(ai, kSeg, src, 0, 2 * kFlicksPerSecond, outPeople, {}, {}, nullptr, true);
    const double fastMs = double(t.elapsed()) / 20.0;
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    t.restart();
    r = matteVideo(ai, kU2, src, 0, 2 * kFlicksPerSecond, outU2, {}, {}, nullptr, false);
    const double slowMs = double(t.elapsed()) / 20.0;
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    const double fp = flicker(outPeople, 20), fu = flicker(outU2, 20);
    std::cout << "[ perf ] per frame (640x480): people " << fastMs << " ms, U2-Net " << slowMs << " ms; flicker people " << fp
              << ", U2-Net " << fu << std::endl;
    EXPECT_LT(fastMs * 3, slowMs);
    EXPECT_LE(fp, fu * 1.1) << "edges at least as steady";
}

TEST(PeopleMatte, SmallU2NetIsFasterForObjects)
{
    const QString small = QStringLiteral("D:/devtools/models/u2netp/model.onnx");
    AiService ai;
    if (!ai.available() || !QFileInfo::exists(small) || !QFileInfo::exists(kU2))
        GTEST_SKIP() << "AI plugin or models not available";
    const QImage img = QImage(kSamples + "fruits.jpg").scaled(960, 540);
    ASSERT_FALSE(img.isNull());
    ai.removeBackground(small, img);
    QElapsedTimer t;
    t.start();
    QImage fast;
    for (int i = 0; i < 3; ++i)
        fast = ai.removeBackground(small, img);
    const double fastMs = t.elapsed() / 3.0;
    ai.removeBackground(kU2, img);
    t.restart();
    QImage best;
    for (int i = 0; i < 2; ++i)
        best = ai.removeBackground(kU2, img);
    const double bestMs = t.elapsed() / 2.0;
    QImage a(fast.size(), QImage::Format_Grayscale8), b(best.size(), QImage::Format_Grayscale8);
    for (int y = 0; y < fast.height(); ++y)
        for (int x = 0; x < fast.width(); ++x) {
            a.scanLine(y)[x] = uchar(qAlpha(fast.pixel(x, y)));
            b.scanLine(y)[x] = uchar(qAlpha(best.pixel(x, y)));
        }
    const double iou = maskIou(a, b);
    std::cout << "[ perf ] 960x540 object cut-out: U2-Net small " << fastMs << " ms, U2-Net " << bestMs
              << " ms; masks agree (IoU) " << iou << std::endl;
    // Measured 2.3x on an idle PC (the model alone: 2.4x); 1.8x while another
    // heavy job ran, so the check allows for a busy machine.
    EXPECT_LT(fastMs * 1.5, bestMs) << "clearly faster";
    EXPECT_GT(iou, 0.75) << "about the same cut-out";
}
