#include "SelfTest.h"

#include "AiService.h"
#include "AppPaths.h"
#include "AppSettings.h"
#include "Exporter.h"
#include "MainWindow.h"
#include "Project.h"
#include "RenderContext.h"
#include "TemplateEngine.h"
#include "TemplateWizard.h"
#include "VideoDecoder.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QSysInfo>
#include <QTextStream>

namespace mf {

int runSelfTest(AppSettings& settings, const QString& reportPath)
{
    QStringList lines;
    bool ok = true;
    QElapsedTimer total;
    total.start();
    auto step = [&](const QString& name, bool passed, const QString& detail = {}) {
        lines << QStringLiteral("[%1] %2%3").arg(passed ? QStringLiteral("PASS") : QStringLiteral("FAIL"), name,
                                                 detail.isEmpty() ? QString() : QStringLiteral(": ") + detail);
        ok = ok && passed;
        return passed;
    };
    lines << QStringLiteral("MotionForge Studio %1 self-test, %2").arg(QStringLiteral(MF_VERSION),
                                                                      QDateTime::currentDateTime().toString(Qt::ISODate));
    lines << QStringLiteral("Windows: %1 (%2)").arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture());
    lines << QStringLiteral("Data folder: %1").arg(QDir::toNativeSeparators(AppPaths::dataRoot()));

    const QDir work(settings.folder(Folder::Temp));
    QDir().mkpath(work.path());
    {
        MainWindow w(settings);
        w.setInteractive(false);
        // 1. Project
        ProjectSettings ps;
        ps.name = QStringLiteral("Self Test");
        ps.width = 1280;
        ps.height = 720;
        const QString projectPath = work.filePath(QStringLiteral("selftest.mfproj"));
        QFile::remove(projectPath);
        if (step(QStringLiteral("Create a project"), w.newProject(ps, projectPath))) {
            // 2. Template video
            TemplateDef tpl;
            for (const TemplateDef& t : loadTemplates({}))
                if (t.id == QLatin1String("youtube-intro"))
                    tpl = t;
            TemplateRequest req;
            req.tpl = tpl;
            req.texts[QStringLiteral("channel")] = QStringLiteral("SELF TEST");
            req.newProject = false;
            req.bestMoments = false;
            req.canvas = QSize(1280, 720);
            const bool generated = !tpl.id.isEmpty() && w.createFromTemplate(req);
            step(QStringLiteral("Build a video from a template"), generated,
                 generated ? QStringLiteral("%1 s").arg(time::toSeconds(w.project()->timeline()->duration()), 0, 'f', 1)
                           : QStringLiteral("template \"youtube-intro\" missing or failed"));
            // 3. Save
            step(QStringLiteral("Save the project"), w.saveProject());
            // 4. Export 2 s of H.264
            const RenderContextPtr ctx = buildRenderContext(*w.project(), {}, false);
            ExportSettings es;
            es.outputPath = work.filePath(QStringLiteral("selftest.mp4"));
            es.codec = VideoCodec::H264;
            es.start = kFlicksPerSecond;
            es.end = 3 * kFlicksPerSecond;
            QFile::remove(es.outputPath);
            QElapsedTimer t;
            t.start();
            const ExportResult r = exportVideo(*ctx, es);
            step(QStringLiteral("Export H.264 video"), r.ok,
                 r.ok ? QStringLiteral("%1 frames in %2 ms with %3, %4 KB").arg(r.frames).arg(t.elapsed()).arg(r.encoder).arg(r.bytes / 1024)
                      : r.error);
            // 5. Read it back: a real picture (not empty / black)?
            VideoDecoder dec;
            bool picture = false;
            QString detail;
            if (r.ok && dec.open(es.outputPath, 2)) {
                const QImage f = dec.frameAt(kFlicksPerSecond, QSize(320, 180));
                if (!f.isNull()) {
                    double sum = 0, sum2 = 0;
                    const QImage g = f.convertToFormat(QImage::Format_Grayscale8);
                    for (int y = 0; y < g.height(); ++y)
                        for (int x = 0; x < g.width(); ++x) {
                            const double v = g.constScanLine(y)[x];
                            sum += v;
                            sum2 += v * v;
                        }
                    const double n = double(g.width()) * g.height();
                    const double sd = std::sqrt(std::max(0.0, sum2 / n - (sum / n) * (sum / n)));
                    picture = sd > 5;
                    detail = QStringLiteral("%1x%2, %3 s, picture contrast %4")
                                 .arg(dec.displaySize().width())
                                 .arg(dec.displaySize().height())
                                 .arg(time::toSeconds(dec.duration()), 0, 'f', 1)
                                 .arg(sd, 0, 'f', 1);
                }
            }
            step(QStringLiteral("Play back the exported video"), picture, detail);
            // 6. Optional AI plugin (information only)
            lines << QStringLiteral("[INFO] AI plugin: %1").arg(w.ai().status());
            QStringList models;
            for (const AiModelInfo& m : aiModels())
                if (QFileInfo(settings.aiModelPath(m.id)).isFile())
                    models << m.id;
            lines << QStringLiteral("[INFO] AI models ready: %1").arg(models.isEmpty() ? QStringLiteral("none") : models.join(QStringLiteral(", ")));
            // 7. Each AI model that is set up: one quick real run.
            AiService& ai = w.ai();
            const QImage probe = [] {
                QImage img(320, 240, QImage::Format_RGB32);
                img.fill(QColor(40, 90, 160));
                QPainter p(&img);
                p.setBrush(QColor(240, 200, 60));
                p.drawEllipse(QRect(110, 70, 100, 100));
                return img;
            }();
            auto path = [&](const char* id) { return settings.aiModelPath(QString::fromLatin1(id)); };
            auto dirOf = [&](const char* id) { return QFileInfo(path(id)).absolutePath(); };
            if (models.contains(QStringLiteral("m2m100"))) {
                const AiService::Translation t = ai.translate(dirOf("m2m100"), {QStringLiteral("Thank you for watching.")}, "en", "si");
                step(QStringLiteral("AI: translate English to Sinhala"), t.ok && !t.lines.value(0).isEmpty(),
                     t.ok ? t.lines.value(0) : t.error);
            }
            for (const char* voice : {"voice-si-roshan", "voice-si-sanuki"})
                if (models.contains(QString::fromLatin1(voice))) {
                    const AiService::Speech s = ai.speak(dirOf(voice), QStringLiteral(u"ආයුබෝවන්."), 1.0);
                    step(QStringLiteral("AI: Sinhala voice %1").arg(QString::fromLatin1(voice).section('-', 2)), s.ok && s.samples.size() > 4000,
                         s.ok ? QStringLiteral("%1 s of speech").arg(double(s.samples.size()) / s.sampleRate, 0, 'f', 1) : s.error);
                }
            if (models.contains(QStringLiteral("clip"))) {
                const QVector<float> e = ai.clipImageEmbedding(dirOf("clip"), probe);
                step(QStringLiteral("AI: CLIP picture description"), e.size() == 512);
            }
            if (models.contains(QStringLiteral("yunet"))) {
                QString err;
                ai.detectFaces(path("yunet"), probe, 0.6f, &err);
                step(QStringLiteral("AI: face detector runs"), err.isEmpty(), err);
            }
            for (const char* matte : {"u2netp", "u2net"})
                if (models.contains(QString::fromLatin1(matte))) {
                    QString err;
                    const QImage cut = ai.removeBackground(path(matte), probe, &err);
                    step(QStringLiteral("AI: background removal (%1)").arg(QString::fromLatin1(matte)), !cut.isNull(), err);
                }
            if (models.contains(QStringLiteral("pphumanseg"))) {
                QString err;
                const QImage a = ai.segmentPeople(path("pphumanseg"), probe, &err);
                step(QStringLiteral("AI: people cut-out"), !a.isNull(), err);
            }
            if (models.contains(QStringLiteral("whisper-small"))) {
                const AiService::Transcript t = ai.transcribe(path("whisper-small"), std::vector<float>(16000, 0.0f), "en");
                step(QStringLiteral("AI: speech to text (Whisper) runs"), t.ok, t.error);
            }
            ai.releaseModels();
        }
    }
    lines << QStringLiteral("Total: %1 s").arg(total.elapsed() / 1000.0, 0, 'f', 1);
    lines << (ok ? QStringLiteral("RESULT: PASSED") : QStringLiteral("RESULT: FAILED"));
    QFile f(reportPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QTextStream out(&f);
        for (const QString& l : lines)
            out << l << '\n';
    }
    return ok ? 0 : 1;
}

} // namespace mf
