// Smart clip choice: best moments (classic analysis) and the template
// generator using them.
#include "ClipAnalysis.h"
#include "TestMedia.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QPainter>
#include <QProcess>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

// 0-2 s blurry · 2-4 s sharp and steady · 4-6 s another shot, shaky · 6-8 s dark.
QString momentsVideo()
{
    const QString f = QDir(test::media().dir).filePath("moments_8s.mp4");
    if (!QFileInfo::exists(f)) {
        QProcess p;
        p.start(QStringLiteral(MF_TEST_FFMPEG_EXE),
                {"-hide_banner", "-loglevel", "error", "-y",
                 "-f", "lavfi", "-i", "testsrc2=s=320x240:r=25:d=2",
                 "-f", "lavfi", "-i", "testsrc2=s=320x240:r=25:d=2",
                 "-f", "lavfi", "-i", "testsrc=s=400x300:r=25:d=2",
                 "-f", "lavfi", "-i", "testsrc2=s=320x240:r=25:d=2",
                 "-filter_complex",
                 "[0]gblur=sigma=6[a];"
                 "[2]crop=320:240:x='40+30*sin(n*1.7)':y='30+25*cos(n*2.3)'[c];"
                 "[3]lutrgb=r=val*0.12:g=val*0.12:b=val*0.12[d];"
                 "[a][1][c][d]concat=n=4:v=1:a=0,format=yuv420p",
                 "-c:v", "libopenh264", "-b:v", "1500k", f});
        p.waitForFinished(120000);
    }
    return f;
}

double avg(const ClipAnalysis& a, Flicks from, Flicks to, float MomentSample::*field)
{
    double s = 0;
    int n = 0;
    for (const MomentSample& m : a.samples)
        if (m.time >= from && m.time < to) {
            s += m.*field;
            ++n;
        }
    return n ? s / n : 0;
}
} // namespace

TEST(Moments, FindsTheGoodPartOfAClip)
{
    const QString video = momentsVideo();
    ASSERT_TRUE(QFileInfo::exists(video));
    QElapsedTimer t;
    t.start();
    const ClipAnalysis a = analyseClip(video, true);
    std::cout << "[ perf ] 8 s clip analysed in " << t.elapsed() << " ms" << std::endl;
    ASSERT_TRUE(a.valid);
    EXPECT_NEAR(a.samples.size(), 32, 2);
    const double sharpA = avg(a, S / 4, 2 * S - S / 4, &MomentSample::sharpness);
    const double sharpB = avg(a, 2 * S + S / 4, 4 * S - S / 4, &MomentSample::sharpness);
    const double steadyB = avg(a, 2 * S + S / 4, 4 * S - S / 4, &MomentSample::steadiness);
    const double steadyC = avg(a, 4 * S + S / 2, 6 * S - S / 4, &MomentSample::steadiness);
    const double expB = avg(a, 2 * S + S / 4, 4 * S - S / 4, &MomentSample::exposure);
    const double expD = avg(a, 6 * S + S / 4, 8 * S, &MomentSample::exposure);
    std::cout << "[ info ] sharp " << sharpA << " / " << sharpB << ", steady " << steadyB << " / " << steadyC
              << ", exposure " << expB << " / " << expD << std::endl;
    EXPECT_LT(sharpA, sharpB - 0.3) << "blur is seen";
    EXPECT_LT(steadyC, steadyB - 0.3) << "shake is seen";
    EXPECT_LT(expD, expB - 0.3) << "darkness is seen";
    // The shot change at 4 s is found (the others are the same picture).
    bool cutAt4 = false;
    for (Flicks c : a.cuts)
        cutAt4 = cutAt4 || std::abs(c - 4 * S) < S / 3;
    EXPECT_TRUE(cutAt4);
    // A 1.5 s scene comes from the sharp, steady part.
    const Flicks best = a.bestStart(S * 3 / 2);
    EXPECT_GE(best, 2 * S - S / 10);
    EXPECT_LE(best + S * 3 / 2, 4 * S + S / 10) << "best start " << time::toSeconds(best);
    // A long scene never crosses the cut at 4 s if it can avoid it.
    const Flicks longStart = a.bestStart(3 * S);
    EXPECT_TRUE(longStart + 3 * S <= 4 * S + S / 10 || longStart >= 4 * S - S / 10);
    // Saved and loaded (cache).
    const ClipAnalysis back = ClipAnalysis::fromJson(a.toJson());
    EXPECT_EQ(back.samples.size(), a.samples.size());
    EXPECT_EQ(back.bestStart(S * 3 / 2), best);
}

TEST(Moments, PhotoScores)
{
    QImage sharp(400, 300, QImage::Format_RGB32);
    // Detailed picture (like a photo: texture everywhere).
    for (int y = 0; y < sharp.height(); ++y)
        for (int x = 0; x < sharp.width(); ++x) {
            const int n = int((x * 7919 + y * 104729) % 61) - 30;
            sharp.setPixel(x, y, qRgb(std::clamp(120 + n + (x / 20 % 2) * 60, 0, 255), std::clamp(140 + n, 0, 255),
                                      std::clamp(160 - n + (y / 15 % 2) * 50, 0, 255)));
        }
    QImage dark = sharp.copy();
    for (int y = 0; y < dark.height(); ++y)
        for (int x = 0; x < dark.width(); ++x)
            dark.setPixel(x, y, QColor(dark.pixel(x, y)).darker(600).rgb());
    const QImage blurry = sharp.scaled(25, 19, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                              .scaled(400, 300, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const MomentSample s = scorePicture(sharp), d = scorePicture(dark), b = scorePicture(blurry);
    EXPECT_GT(s.score, d.score + 0.1);
    EXPECT_GT(s.sharpness, b.sharpness + 0.3);
    EXPECT_GT(s.exposure, d.exposure + 0.3);
}

TEST(Moments, FullHdSpeed)
{
    const QString hd = test::media().hd; // 1920x1080, 30 fps, 4 s
    QElapsedTimer t;
    t.start();
    const ClipAnalysis a = analyseClip(hd, true);
    const double ms = double(t.elapsed());
    std::cout << "[ perf ] 4 s of 1080p30 analysed in " << ms << " ms (" << ms / 4.0 << " ms per second of video)" << std::endl;
    ASSERT_TRUE(a.valid);
    EXPECT_LT(ms, 4000) << "faster than real time";
}
