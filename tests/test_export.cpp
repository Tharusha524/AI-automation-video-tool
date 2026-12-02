// Phase 7: export. Every test writes real files, checks them with FFmpeg's
// own tools and our decoders, and compares exported frames with the preview.

#include "AppSettings.h"
#include "AudioDecoder.h"
#include "AudioMixer.h"
#include "Compositor.h"
#include "Encoders.h"
#include "ExportDialog.h"
#include "Exporter.h"
#include "LayerContent.h"
#include "MainWindow.h"
#include "MediaImporter.h"
#include "MediaProbe.h"
#include "Project.h"
#include "RenderContext.h"
#include "RenderQueue.h"
#include "TestMedia.h"
#include "TimelineCommands.h"
#include "VideoDecoder.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDockWidget>
#include <QMainWindow>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <iostream>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

QString ffprobeExe()
{
    return QFileInfo(QStringLiteral(MF_TEST_FFMPEG_EXE)).dir().filePath(QStringLiteral("ffprobe.exe"));
}

// Full decode with ffmpeg.exe: returns its error output (empty = clean).
QString decodeErrors(const QString& file)
{
    QProcess p;
    p.start(QStringLiteral(MF_TEST_FFMPEG_EXE), {"-v", "error", "-i", file, "-f", "null", "-"});
    p.waitForFinished(120000);
    return QString::fromUtf8(p.readAllStandardError()).trimmed() + (p.exitCode() != 0 ? QStringLiteral(" (exit code)") : QString());
}

int countFrames(const QString& file)
{
    QProcess p;
    p.start(ffprobeExe(), {"-v", "error", "-count_frames", "-select_streams", "v:0", "-show_entries",
                           "stream=nb_read_frames", "-of", "csv=p=0", file});
    p.waitForFinished(120000);
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed().toInt();
}

QString probeField(const QString& file, const QString& stream, const QString& field)
{
    QProcess p;
    p.start(ffprobeExe(), {"-v", "error", "-select_streams", stream, "-show_entries", "stream=" + field, "-of",
                           "csv=p=0", file});
    p.waitForFinished(60000);
    return QString::fromUtf8(p.readAllStandardOutput()).trimmed();
}

// Luma PSNR: measures coding quality without the (normal) loss of colour
// detail from 4:2:0 subsampling on the test pattern's hard colour edges.
double lumaPsnr(const QImage& a0, const QImage& b0)
{
    const QImage a = a0.convertToFormat(QImage::Format_RGB32);
    const QImage b = b0.convertToFormat(QImage::Format_RGB32).scaled(a.size());
    double se = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* pa = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* pb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            auto Y = [](QRgb c) { return 0.2126 * qRed(c) + 0.7152 * qGreen(c) + 0.0722 * qBlue(c); };
            const double d = Y(pa[x]) - Y(pb[x]);
            se += d * d;
        }
    }
    const double mse = se / (double(a.width()) * a.height());
    return mse <= 1e-9 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
}

// Largest difference of the average R, G or B (a wrong colour matrix or
// range shows up here even when detail is fine).
double meanColourShift(const QImage& a0, const QImage& b0)
{
    const QImage a = a0.convertToFormat(QImage::Format_RGB32);
    const QImage b = b0.convertToFormat(QImage::Format_RGB32).scaled(a.size());
    double s[2][3] = {};
    for (int k = 0; k < 2; ++k) {
        const QImage& img = k ? b : a;
        for (int y = 0; y < img.height(); ++y) {
            const QRgb* px = reinterpret_cast<const QRgb*>(img.constScanLine(y));
            for (int x = 0; x < img.width(); ++x) {
                s[k][0] += qRed(px[x]);
                s[k][1] += qGreen(px[x]);
                s[k][2] += qBlue(px[x]);
            }
        }
    }
    const double n = double(a.width()) * a.height();
    return std::max({std::abs(s[0][0] - s[1][0]), std::abs(s[0][1] - s[1][1]), std::abs(s[0][2] - s[1][2])}) / n;
}

double psnr(const QImage& a0, const QImage& b0)
{
    const QImage a = a0.convertToFormat(QImage::Format_RGB32);
    const QImage b = b0.convertToFormat(QImage::Format_RGB32).scaled(a.size());
    double se = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb* pa = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* pb = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            const int dr = qRed(pa[x]) - qRed(pb[x]), dg = qGreen(pa[x]) - qGreen(pb[x]), db = qBlue(pa[x]) - qBlue(pb[x]);
            se += dr * dr + dg * dg + db * db;
        }
    }
    const double mse = se / (3.0 * a.width() * a.height());
    return mse <= 1e-9 ? 99.0 : 10.0 * std::log10(255.0 * 255.0 / mse);
}

// A small project: video clip with sound, an animated text layer on top.
RenderContextPtr makeProject(Project& p, QSize canvas = {640, 360})
{
    ProjectSettings ps;
    ps.width = canvas.width();
    ps.height = canvas.height();
    ps.frameRate = {30, 1};
    p.setSettings(ps);
    const ImportOutcome o = MediaImporter::importOne(test::media().video, nullptr);
    EXPECT_TRUE(o.error.isEmpty());
    p.insertMedia(0, o.item);
    timeline_ops::addMedia(p, o.item.id, p.timeline()->trackIds(TrackType::Video)[0],
                           p.timeline()->trackIds(TrackType::Audio)[0], 0, 0);
    TextStyle ts;
    ts.text = QStringLiteral("Export test");
    ts.size = 48;
    ts.fill = 0xFFFFD54F;
    timeline_ops::addGenerated(p, ClipKind::Text, ts.toJson(), S / 2, S);
    return buildRenderContext(p, {}, false);
}

QString outFile(const QTemporaryDir& dir, const QString& name) { return QDir(dir.path()).filePath(name); }
} // namespace

TEST(Encoders, AvailableAndBenchmarked)
{
    const QVector<EncoderInfo> h264 = availableEncoders(VideoCodec::H264);
    ASSERT_FALSE(h264.isEmpty());
    bool software = false;
    for (const EncoderInfo& e : h264)
        software = software || !e.hardware;
    EXPECT_TRUE(software) << "a software H.264 encoder is always there as the fallback";
    for (VideoCodec c : {VideoCodec::HEVC, VideoCodec::AV1, VideoCodec::VP9, VideoCodec::ProRes})
        EXPECT_FALSE(availableEncoders(c).isEmpty()) << codecDisplayName(c).toStdString();

    QHash<QString, double> bench;
    for (const EncoderInfo& e : h264) {
        const EncoderBenchmark b = benchmarkEncoder(e.name, {1920, 1080}, 45);
        std::cout << "[ perf ] encoder " << e.name.toStdString() << ": "
                  << (b.ok ? QString::number(b.fps, 'f', 1).toStdString() + " fps at 1080p" : "failed: " + b.error.toStdString())
                  << std::endl;
        bench[e.name] = b.ok ? b.fps : -1;
        if (!e.hardware)
            EXPECT_TRUE(b.ok) << b.error.toStdString();
    }
    // The order puts the fastest working encoder first.
    const QStringList order = encoderOrder(VideoCodec::H264, bench);
    ASSERT_FALSE(order.isEmpty());
    for (const QString& n : order)
        if (bench.value(n) > 0)
            EXPECT_GE(bench.value(order.first()), bench.value(n));
    // An encoder that can't work here (no NVIDIA GPU) fails cleanly with a reason.
    const EncoderBenchmark nv = benchmarkEncoder("h264_nvenc", {640, 360}, 5);
    EXPECT_FALSE(nv.ok);
    EXPECT_FALSE(nv.error.isEmpty());
}

TEST(Export, H264FilePlaysAndMatchesThePreview)
{
    QTemporaryDir dir;
    Project p;
    const RenderContextPtr ctx = makeProject(p);
    ASSERT_EQ(ctx->timeline.duration, 2 * S);
    ExportSettings s;
    s.outputPath = outFile(dir, "out.mp4");
    s.codec = VideoCodec::H264;
    s.encoder = "libopenh264";
    int progressCalls = 0, lastFrame = 0;
    const ExportResult r = exportVideo(*ctx, s, {}, [&](const ExportProgress& pr) {
        ++progressCalls;
        EXPECT_GE(pr.frame, lastFrame);
        lastFrame = pr.frame;
        EXPECT_EQ(pr.totalFrames, 60);
    });
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(r.encoder, "libopenh264");
    EXPECT_EQ(r.frames, 60);
    EXPECT_GT(progressCalls, 0);
    EXPECT_EQ(lastFrame, 60);
    EXPECT_FALSE(QFileInfo::exists(s.outputPath + ".part"));
    std::cout << "[ perf ] export 2 s 640x360 H.264: " << r.seconds << " s" << std::endl;

    // Standard tools read it cleanly: frames, size, rate, codecs, colour tags.
    EXPECT_EQ(decodeErrors(r.path), "");
    EXPECT_EQ(countFrames(r.path), 60);
    const ProbeResult pr = probeMedia(r.path);
    ASSERT_TRUE(pr.ok);
    EXPECT_EQ(pr.info.width, 640);
    EXPECT_EQ(pr.info.height, 360);
    EXPECT_EQ(pr.info.frameRate, (Rational{30, 1}));
    EXPECT_EQ(pr.info.videoCodec, "h264");
    EXPECT_EQ(pr.info.audioCodec, "aac");
    EXPECT_NEAR(time::toSeconds(pr.info.duration), 2.0, 0.05);
    EXPECT_EQ(probeField(r.path, "v:0", "color_space"), "bt709");
    EXPECT_EQ(probeField(r.path, "v:0", "pix_fmt"), "yuv420p");

    // Exported frames look like the preview (same compositor; only lossy coding differs).
    Compositor comp;
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(r.path));
    for (int f : {0, 20, 45, 59}) {
        const Flicks t = time::frameToFlicks(f, {30, 1});
        const QImage preview = comp.render(*ctx, t, {640, 360});
        const QImage exported = dec.frameAt(t, {640, 360});
        ASSERT_FALSE(exported.isNull());
        const double q = lumaPsnr(preview, exported);
        EXPECT_GT(q, 33.0) << "frame " << f << " luma PSNR " << q;
        EXPECT_GT(psnr(preview, exported), 27.0) << "frame " << f;
        EXPECT_LT(meanColourShift(preview, exported), 1.5) << "frame " << f << ": colours must not shift";
        std::cout << "[ info ] frame " << f << ": luma PSNR " << q << " dB, RGB PSNR " << psnr(preview, exported)
                  << " dB, mean colour shift " << meanColourShift(preview, exported) << std::endl;
    }

    // Audio: same sound as the mixer (correlation), same length as the video.
    AudioDecoder ad;
    ASSERT_TRUE(ad.open(r.path));
    const int n = 48000;
    std::vector<float> a(2 * n), b(2 * n);
    ad.read(24000, n, a.data());
    AudioMixer mixer;
    mixer.mix(*ctx, 24000, n, b.data());
    double ab = 0, aa = 0, bb = 0;
    for (int i = 0; i < 2 * n; ++i) {
        ab += double(a[i]) * b[i];
        aa += double(a[i]) * a[i];
        bb += double(b[i]) * b[i];
    }
    ASSERT_GT(bb, 1.0) << "test clip has sound";
    EXPECT_GT(ab / std::sqrt(aa * bb), 0.95) << "exported audio matches the mix (AAC is lossy)";
    EXPECT_NEAR(time::toSeconds(ad.duration()), 2.0, 0.05) << "audio and video end together";
}

TEST(Export, EveryCodecProducesAPlayableFile)
{
    QTemporaryDir dir;
    Project p;
    const RenderContextPtr ctx = makeProject(p, {384, 216}); // multiples of 8 (Kvazaar)
    struct Case { VideoCodec codec; const char* vcodec; const char* acodec; };
    const Case cases[] = {{VideoCodec::H264, "h264", "aac"},    {VideoCodec::HEVC, "hevc", "aac"},
                          {VideoCodec::AV1, "av1", "aac"},      {VideoCodec::VP9, "vp9", "opus"},
                          {VideoCodec::ProRes, "prores", "pcm_s16le"}};
    for (const Case& c : cases) {
        for (const EncoderInfo& e : availableEncoders(c.codec)) {
            if (e.hardware)
                continue; // hardware is tested separately
            ExportSettings s;
            s.codec = c.codec;
            s.encoder = e.name;
            s.end = S; // 1 second
            s.outputPath = outFile(dir, e.name + "." + fileExtension(c.codec));
            const ExportResult r = exportVideo(*ctx, s);
            ASSERT_TRUE(r.ok) << e.name.toStdString() << ": " << r.error.toStdString();
            EXPECT_EQ(r.encoder, e.name) << "no fallback needed";
            EXPECT_EQ(decodeErrors(r.path), "") << e.name.toStdString();
            EXPECT_EQ(countFrames(r.path), 30) << e.name.toStdString();
            const ProbeResult pr = probeMedia(r.path);
            EXPECT_EQ(pr.info.videoCodec, c.vcodec);
            EXPECT_EQ(pr.info.audioCodec, c.acodec);
            std::cout << "[ info ] " << e.name.toStdString() << ": " << QFileInfo(r.path).size() / 1024 << " KB in "
                      << r.seconds << " s" << std::endl;
        }
    }
}

TEST(Export, HardwareEncoderWhenItWorks)
{
    const EncoderBenchmark b = benchmarkEncoder("h264_qsv", {640, 360}, 10);
    if (!b.ok)
        GTEST_SKIP() << "Quick Sync not usable on this PC: " << b.error.toStdString();
    QTemporaryDir dir;
    Project p;
    const RenderContextPtr ctx = makeProject(p);
    for (const char* name : {"h264_qsv", "hevc_qsv"}) {
        ExportSettings s;
        s.codec = QString(name).startsWith("h264") ? VideoCodec::H264 : VideoCodec::HEVC;
        s.encoder = name;
        s.outputPath = outFile(dir, QString(name) + ".mp4");
        const ExportResult r = exportVideo(*ctx, s);
        ASSERT_TRUE(r.ok) << name << ": " << r.error.toStdString();
        EXPECT_EQ(r.encoder, name);
        EXPECT_EQ(decodeErrors(r.path), "") << name;
        EXPECT_EQ(countFrames(r.path), 60) << name;
        Compositor comp;
        VideoDecoder dec;
        ASSERT_TRUE(dec.open(r.path));
        const Flicks t = time::frameToFlicks(30, {30, 1});
        const QImage preview = comp.render(*ctx, t, {640, 360});
        const QImage exported = dec.frameAt(t, {640, 360});
        EXPECT_GT(lumaPsnr(preview, exported), 30.0) << name;
        EXPECT_LT(meanColourShift(preview, exported), 1.5) << name;
    }
}

TEST(Export, FallsBackWhenAnEncoderFails)
{
    QTemporaryDir dir;
    Project p;
    const RenderContextPtr ctx = makeProject(p, {320, 180});
    ExportSettings s;
    s.codec = VideoCodec::H264;
    s.encoder = "h264_nvenc"; // exists in FFmpeg but needs an NVIDIA GPU
    s.end = S / 2;
    s.outputPath = outFile(dir, "fallback.mp4");
    const ExportResult r = exportVideo(*ctx, s);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_NE(r.encoder, "h264_nvenc");
    ASSERT_FALSE(r.warnings.isEmpty());
    EXPECT_TRUE(r.warnings.first().contains("h264_nvenc")) << r.warnings.first().toStdString();
    EXPECT_EQ(decodeErrors(r.path), "");
}

TEST(Export, CancelLeavesNoFiles)
{
    QTemporaryDir dir;
    Project p;
    const RenderContextPtr ctx = makeProject(p);
    ExportSettings s;
    s.encoder = "libopenh264";
    s.outputPath = outFile(dir, "cancelled.mp4");
    std::atomic<bool> cancel{false};
    const ExportResult r = exportVideo(*ctx, s, {}, [&](const ExportProgress& pr) {
        if (pr.frame >= 10)
            cancel = true;
    }, &cancel);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.cancelled);
    EXPECT_TRUE(r.error.isEmpty());
    EXPECT_FALSE(QFileInfo::exists(s.outputPath));
    EXPECT_FALSE(QFileInfo::exists(s.outputPath + ".part"));
    EXPECT_EQ(QDir(dir.path()).entryList(QDir::Files).size(), 0);

    // An existing file is only replaced by a complete new one.
    QFile old(s.outputPath);
    ASSERT_TRUE(old.open(QIODevice::WriteOnly));
    old.write("previous export");
    old.close();
    cancel = false;
    exportVideo(*ctx, s, {}, [&](const ExportProgress& pr) {
        if (pr.frame >= 5)
            cancel = true;
    }, &cancel);
    EXPECT_EQ(QFileInfo(s.outputPath).size(), qint64(strlen("previous export"))) << "untouched after cancel";
    cancel = false;
    const ExportResult full = exportVideo(*ctx, s, {}, {}, &cancel);
    ASSERT_TRUE(full.ok);
    EXPECT_EQ(full.path, s.outputPath);
    EXPECT_GT(QFileInfo(s.outputPath).size(), 1000);
}

TEST(Export, ProblemsAreReportedClearly)
{
    QTemporaryDir dir;
    Project empty;
    const RenderContextPtr none = buildRenderContext(empty, {}, false);
    ExportSettings s;
    s.outputPath = outFile(dir, "x.mp4");
    ExportResult r = exportVideo(*none, s);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.error.contains("empty")) << r.error.toStdString();

    Project p;
    const RenderContextPtr ctx = makeProject(p, {320, 180});
    s.outputPath = QDir(dir.path()).filePath("no/such/folder/x.mp4");
    r = exportVideo(*ctx, s);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.error.contains("does not exist")) << r.error.toStdString();

    s.outputPath = outFile(dir, "x.mp4");
    s.transparent = true; // H.264 has no alpha
    r = exportVideo(*ctx, s);
    EXPECT_FALSE(r.ok);
    EXPECT_TRUE(r.error.contains("transparent")) << r.error.toStdString();
    EXPECT_EQ(QDir(dir.path()).entryList(QDir::Files).size(), 0) << "nothing written on errors";
}

TEST(Export, TransparentBackgroundKeepsAlpha)
{
    QTemporaryDir dir;
    Project p;
    ProjectSettings ps;
    ps.width = 320;
    ps.height = 180;
    p.setSettings(ps);
    TextStyle ts;
    ts.text = QStringLiteral("LOGO");
    ts.size = 60;
    timeline_ops::addGenerated(p, ClipKind::Text, ts.toJson(), 0, S);
    const RenderContextPtr ctx = buildRenderContext(p, {}, false);
    for (VideoCodec c : {VideoCodec::ProRes, VideoCodec::VP9}) {
        ExportSettings s;
        s.codec = c;
        s.transparent = true;
        s.audio = false;
        s.outputPath = outFile(dir, "alpha." + fileExtension(c));
        const ExportResult r = exportVideo(*ctx, s);
        ASSERT_TRUE(r.ok) << r.error.toStdString();
        EXPECT_EQ(decodeErrors(r.path), "");
        const QString pix = probeField(r.path, "v:0", "pix_fmt");
        if (c == VideoCodec::ProRes)
            EXPECT_TRUE(pix.startsWith("yuva")) << pix.toStdString();
        else { // VP9 keeps alpha in a side channel, flagged in the WebM header
            QProcess pp;
            pp.start(ffprobeExe(), {"-v", "error", "-select_streams", "v:0", "-show_entries", "stream_tags=alpha_mode",
                                    "-of", "csv=p=0", r.path});
            pp.waitForFinished(60000);
            EXPECT_EQ(QString::fromUtf8(pp.readAllStandardOutput()).trimmed(), "1");
        }
    }
}

TEST(RenderQueue, RunsJobsInOrderAndCancels)
{
    QTemporaryDir dir;
    Project p;
    const RenderContextPtr ctx = makeProject(p, {320, 180});
    RenderQueue q;
    QHash<QString, double> bench;
    bench["libopenh264"] = 100; // skip encoder tests in this unit test
    bench["h264_qsv"] = -1;
    q.setBenchmark(bench);
    QVector<int> finished;
    QObject::connect(&q, &RenderQueue::jobFinished, [&](int id) { finished << id; });
    ExportSettings s;
    s.end = S;
    s.outputPath = outFile(dir, "a.mp4");
    const int a = q.add("A", ctx, s);
    s.outputPath = outFile(dir, "b.mp4");
    const int b = q.add("B", ctx, s);
    s.outputPath = outFile(dir, "c.mp4");
    const int c = q.add("C", ctx, s);
    EXPECT_TRUE(q.isBusy());
    q.cancel(b); // still waiting -> skipped
    ASSERT_TRUE(q.waitForIdle(120000));
    EXPECT_EQ(q.job(a)->status, RenderQueue::Status::Done);
    EXPECT_EQ(q.job(b)->status, RenderQueue::Status::Cancelled);
    EXPECT_EQ(q.job(c)->status, RenderQueue::Status::Done);
    EXPECT_EQ(finished, (QVector<int>{a, c}));
    EXPECT_TRUE(QFileInfo::exists(outFile(dir, "a.mp4")));
    EXPECT_FALSE(QFileInfo::exists(outFile(dir, "b.mp4")));
    EXPECT_TRUE(RenderQueue::statusText(*q.job(a)).startsWith("Done"));
    q.clearFinished();
    EXPECT_TRUE(q.jobs().isEmpty());
}

TEST(ExportDialog, PresetsChooseFormatSizeAndCheckProblems)
{
    QTemporaryDir dir;
    Project p;
    const RenderContextPtr ctx = makeProject(p, {1920, 1080});
    ExportDialog dlg(ctx, "My Ad", *AppSettings::global(), {{"libopenh264", 50.0}, {"h264_qsv", 25.0}});
    dlg.setOutputPath(outFile(dir, "My Ad.mp4"));
    ExportSettings s = dlg.exportSettings();
    EXPECT_EQ(s.codec, VideoCodec::H264);
    EXPECT_EQ(s.size, QSize(1920, 1080));
    EXPECT_TRUE(s.encoder.isEmpty()) << "automatic by default";
    EXPECT_TRUE(dlg.problem().isEmpty()) << dlg.problem().toStdString();

    ASSERT_TRUE(dlg.selectPreset("mp4-720"));
    EXPECT_EQ(dlg.exportSettings().size, QSize(1280, 720));
    ASSERT_TRUE(dlg.selectPreset("alpha-prores"));
    s = dlg.exportSettings();
    EXPECT_EQ(s.codec, VideoCodec::ProRes);
    EXPECT_TRUE(s.transparent);
    EXPECT_TRUE(s.outputPath.endsWith(".mov")) << "extension follows the format";

    dlg.setOutputPath(QDir(dir.path()).filePath("missing/x.mov"));
    EXPECT_FALSE(dlg.problem().isEmpty());
    dlg.setOutputPath(outFile(dir, "x.mp4"));
    EXPECT_TRUE(dlg.problem().contains(".mov")) << dlg.problem().toStdString();
}

TEST(MainWindow, ExportsThroughTheRenderQueue)
{
    QTemporaryDir dir;
    AppSettings::global()->setEncoderBenchmark({});
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(ProjectSettings{}, outFile(dir, "Export.mfproj")));
    Project* p = w.project();
    ProjectSettings ps = p->settings();
    ps.width = 640;
    ps.height = 360;
    p->setSettings(ps);
    const ImportOutcome o = MediaImporter::importOne(test::media().video, nullptr);
    p->insertMedia(0, o.item);
    timeline_ops::addMedia(*p, o.item.id, p->timeline()->trackIds(TrackType::Video)[0],
                           p->timeline()->trackIds(TrackType::Audio)[0], 0, 0);

    ExportSettings s;
    s.outputPath = outFile(dir, "Export.mp4"); // automatic encoder: tested on this first export
    const int id = w.queueExport(s, "Export.mp4");
    ASSERT_GT(id, 0);
    // Editing right away doesn't change the queued export (it has a snapshot).
    timeline_ops::deleteClips(*p, {p->timeline()->tracks()[0].clips[0].id}, false);
    ASSERT_TRUE(w.renderQueue()->waitForIdle(120000));
    const RenderQueue::Job* j = w.renderQueue()->job(id);
    ASSERT_EQ(j->status, RenderQueue::Status::Done) << j->result.error.toStdString();
    EXPECT_EQ(countFrames(j->result.path), 60);
    EXPECT_EQ(decodeErrors(j->result.path), "");
    const QHash<QString, double> bench = AppSettings::global()->encoderBenchmark();
    EXPECT_FALSE(bench.isEmpty()) << "encoder test results are saved for next time";
    EXPECT_EQ(j->result.encoder, encoderOrder(VideoCodec::H264, bench).first()) << "fastest working encoder used";
    std::cout << "[ info ] automatic choice: " << j->result.encoder.toStdString() << std::endl;
}

TEST(MainWindow, OldLayoutsGetTheRenderQueueAsATab)
{
    QTemporaryDir dir;
    const QString file = outFile(dir, "Old.mfproj");
    QByteArray oldState;
    {
        // The panels of v0.6 (no Render Queue yet), saved the same way.
        QMainWindow a;
        a.setCentralWidget(new QWidget(&a));
        for (const char* name : {"dock.mediaLibrary", "dock.effects", "dock.inspector", "dock.timeline", "dock.animation"}) {
            auto* d = new QDockWidget(&a);
            d->setObjectName(name);
            a.addDockWidget(QString(name) == "dock.inspector" ? Qt::RightDockWidgetArea
                            : QString(name).startsWith("dock.timeline") || QString(name) == "dock.animation"
                                ? Qt::BottomDockWidgetArea
                                : Qt::LeftDockWidgetArea,
                            d);
        }
        oldState = a.saveState();
    }
    EXPECT_FALSE(layoutHasDock(oldState, "dock.renderQueue"));
    EXPECT_TRUE(layoutHasDock(oldState, "dock.timeline"));
    {
        MainWindow b(*AppSettings::global());
        b.setInteractive(false);
        ASSERT_TRUE(b.newProject(ProjectSettings{}, file));
        b.project()->setWorkspaceState(oldState);
        ASSERT_TRUE(b.saveProject());
    }
    MainWindow c(*AppSettings::global());
    c.setInteractive(false);
    ASSERT_TRUE(c.openProject(file));
    QDockWidget* queue = c.findChild<QDockWidget*>("dock.renderQueue");
    QDockWidget* anim = c.findChild<QDockWidget*>("dock.animation");
    ASSERT_TRUE(queue && anim);
    EXPECT_TRUE(c.tabifiedDockWidgets(anim).contains(queue)) << "placed as a tab, not squeezing the timeline";
}

TEST(MainWindow, CtrlMOpensTheExportDialog)
{
    QTemporaryDir dir;
    MainWindow w(*AppSettings::global());
    w.setInteractive(false);
    ASSERT_TRUE(w.newProject(ProjectSettings{}, outFile(dir, "Keys.mfproj")));
    TextStyle ts;
    ts.text = "Hello";
    timeline_ops::addGenerated(*w.project(), ClipKind::Text, ts.toJson(), 0, S);
    QAction* exportAction = nullptr;
    for (QAction* a : w.findChildren<QAction*>())
        if (a->shortcut() == QKeySequence(Qt::CTRL | Qt::Key_M))
            exportAction = a;
    ASSERT_TRUE(exportAction) << "File > Export Video has Ctrl+M";
    EXPECT_TRUE(exportAction->isEnabled());
    bool opened = false;
    QTimer::singleShot(300, [&] {
        if (auto* d = qobject_cast<ExportDialog*>(QApplication::activeModalWidget())) {
            opened = true;
            EXPECT_TRUE(d->problem().isEmpty()) << d->problem().toStdString();
            d->reject();
        }
    });
    exportAction->trigger();
    EXPECT_TRUE(opened);
    EXPECT_EQ(w.renderQueue()->jobs().size(), 0) << "cancelled: nothing queued";
}

TEST(ExportDialog, ExportsAPartOfTheTimeline)
{
    QTemporaryDir dir;
    Project p;
    const RenderContextPtr ctx = makeProject(p, {320, 180});
    ExportDialog dlg(ctx, "Range", *AppSettings::global(), {{"libopenh264", 50.0}}, nullptr, {S / 2, 3 * S / 2});
    dlg.setOutputPath(outFile(dir, "range.mp4"));
    ExportSettings s = dlg.exportSettings();
    EXPECT_EQ(s.start, 0);
    EXPECT_EQ(s.end, -1) << "whole timeline by default";
    dlg.setRange(1);
    s = dlg.exportSettings();
    EXPECT_EQ(s.start, S / 2);
    EXPECT_EQ(s.end, 3 * S / 2) << "selected clips' span";
    dlg.setRange(2, 0.25, 1.25);
    s = dlg.exportSettings();
    EXPECT_EQ(exportFrameCount(*ctx, s), 30);
    const ExportResult r = exportVideo(*ctx, s);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(countFrames(r.path), 30);
    // The first exported frame is the timeline at 0.25 s.
    Compositor comp;
    VideoDecoder dec;
    ASSERT_TRUE(dec.open(r.path));
    EXPECT_GT(lumaPsnr(comp.render(*ctx, S / 4, {320, 180}), dec.frameAt(0, {320, 180})), 33.0);
}

TEST(About, LicenseNoticesAreBuiltIntoTheApp)
{
    MainWindow w(*AppSettings::global()); // registers the resources
    QFile f(":/about/THIRD-PARTY-NOTICES.md");
    ASSERT_TRUE(f.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(f.readAll());
    for (const char* must : {"LGPL-3.0", "FFmpeg", "Qt", "miniaudio", "whisper.cpp", "ONNX Runtime", "--enable-gpl"})
        EXPECT_TRUE(text.contains(must)) << must;
}
