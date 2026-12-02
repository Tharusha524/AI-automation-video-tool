#include "AiService.h"

#include "AiPluginApi.h"
#include "AppSettings.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QThread>

namespace mf {

const QVector<AiModelInfo>& aiModels()
{
    static const QVector<AiModelInfo> list = {
        {"whisper-small", "Whisper Small", "subtitles", "model.bin", "whisper-small", 190, "MIT (OpenAI Whisper)", true,
         "Speech to text in ~100 languages. Fast on this PC (about real time or better)."},
        {"whisper-large-turbo", "Whisper Large Turbo", "subtitles", "model.bin", "whisper-large-turbo", 1600,
         "MIT (OpenAI Whisper)", true, "More accurate, several times slower and uses more memory."},
        {"whisper-sinhala", "Whisper (Sinhala fine-tune)", "subtitles", "model.bin", "whisper-sinhala", 190,
         "Unknown (community model)", false,
         "Better Sinhala, but its license is unknown: personal use only until the source is verified."},
        {"u2net", "U²-Net (background removal)", "matte", "model.onnx", "u2net", 176, "Apache 2.0", true,
         "Cuts out the main subject of a photo (people, products, animals)."},
    };
    return list;
}

const AiModelInfo* aiModel(const QString& id)
{
    for (const AiModelInfo& m : aiModels())
        if (m.id == id)
            return &m;
    return nullptr;
}

QHash<QString, QString> findAiModels(const QString& folder)
{
    QHash<QString, QString> found;
    QDirIterator it(folder, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    QStringList dirs{folder};
    while (it.hasNext()) {
        const QString d = it.next();
        if (QDir(folder).relativeFilePath(d).count(QLatin1Char('/')) < 4)
            dirs << d;
    }
    for (const QString& d : dirs)
        for (const AiModelInfo& m : aiModels()) {
            if (found.contains(m.id) || QFileInfo(d).fileName().compare(m.folderHint, Qt::CaseInsensitive) != 0)
                continue;
            const QString f = QDir(d).filePath(m.fileName);
            if (QFileInfo(f).isFile() && QFileInfo(f).size() > 1024 * 1024)
                found[m.id] = QDir::cleanPath(f);
        }
    return found;
}

QString configuredModel(const AppSettings& settings, const QString& task, QString* modelId)
{
    for (const AiModelInfo& m : aiModels()) {
        if (m.task != task)
            continue;
        const QString p = settings.aiModelPath(m.id);
        if (!p.isEmpty() && QFileInfo(p).isFile()) {
            if (modelId) *modelId = m.id;
            return p;
        }
    }
    return {};
}

AiService::AiService(const QString& pluginPath)
    : m_path(pluginPath.isEmpty() ? QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("MotionForgeAI.dll"))
                                  : pluginPath)
{
}

bool AiService::available()
{
    if (!m_tried) {
        m_tried = true;
        if (!QFileInfo::exists(m_path)) {
            m_error = QObject::tr("The AI plugin (MotionForgeAI.dll) is not installed. Everything else works normally.");
        } else {
            m_lib.setFileName(m_path);
            if (!m_lib.load()) {
                m_error = QObject::tr("The AI plugin could not be loaded: %1").arg(m_lib.errorString());
            } else if (auto fn = reinterpret_cast<MfAiApiFn>(m_lib.resolve("mf_ai_api"))) {
                const MfAiApi* api = fn();
                if (api && api->version == MF_AI_API_VERSION)
                    m_api = api;
                else
                    m_error = QObject::tr("The AI plugin is a different version. Please reinstall it.");
            } else {
                m_error = QObject::tr("MotionForgeAI.dll is not a MotionForge AI plugin.");
            }
        }
    }
    return m_api != nullptr;
}

QString AiService::status()
{
    if (available())
        return QObject::tr("AI plugin loaded: %1").arg(QString::fromUtf8(m_api->info()));
    return m_error;
}

AiService::Transcript AiService::transcribe(const QString& modelPath, const std::vector<float>& samples,
                                            const QString& language, const std::function<void(int)>& progress,
                                            const std::atomic<bool>* cancel, int maxChars)
{
    Transcript t;
    if (!available()) {
        t.error = m_error;
        return t;
    }
    if (samples.size() < 16000 / 4) {
        t.error = QObject::tr("There is too little audio to transcribe.");
        return t;
    }
    struct Ctx {
        Transcript* t;
        const std::function<void(int)>* progress;
    } ctx{&t, &progress};
    volatile int cancelFlag = 0;
    // Mirror the atomic flag into the plain int the C interface reads.
    std::atomic<bool> done{false};
    QThread* watcher = nullptr;
    if (cancel) {
        watcher = QThread::create([&] {
            while (!done) {
                if (cancel->load())
                    cancelFlag = 1;
                QThread::msleep(50);
            }
        });
        watcher->start();
    }
    char err[512] = {}, lang[16] = {};
    const QByteArray model = modelPath.toUtf8();
    const QByteArray langCode = (language.isEmpty() ? QStringLiteral("auto") : language).toUtf8();
    const int threads = std::max(1, QThread::idealThreadCount() / 2); // physical cores
    const int rc = m_api->transcribe(
        model.constData(), samples.data(), int(samples.size()), langCode.constData(), threads, maxChars,
        [](const MfAiSegment* s, void* u) {
            auto* c = static_cast<Ctx*>(u);
            c->t->segments.push_back({time::fromSeconds(s->start), time::fromSeconds(s->end), QString::fromUtf8(s->text)});
        },
        [](int p, void* u) {
            auto* c = static_cast<Ctx*>(u);
            if (*c->progress)
                (*c->progress)(p);
        },
        &ctx, &cancelFlag, lang, int(sizeof(lang)), err, int(sizeof(err)));
    done = true;
    if (watcher) {
        watcher->wait();
        delete watcher;
    }
    t.cancelled = cancel && cancel->load();
    t.ok = rc == 0;
    t.language = QString::fromUtf8(lang);
    if (!t.ok && !t.cancelled)
        t.error = QString::fromUtf8(err);
    return t;
}

QImage AiService::removeBackground(const QString& modelPath, const QImage& image, QString* error)
{
    if (!available()) {
        if (error) *error = m_error;
        return {};
    }
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    std::vector<unsigned char> alpha(size_t(rgba.width()) * rgba.height());
    char err[512] = {};
    const QByteArray model = modelPath.toUtf8();
    const int rc = m_api->matte(model.constData(), rgba.constBits(), rgba.width(), rgba.height(), int(rgba.bytesPerLine()),
                                alpha.data(), std::max(1, QThread::idealThreadCount() / 2), err, int(sizeof(err)));
    if (rc != 0) {
        if (error) *error = QString::fromUtf8(err);
        return {};
    }
    QImage out = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < out.height(); ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(out.scanLine(y));
        for (int x = 0; x < out.width(); ++x) {
            const int a = alpha[size_t(y) * out.width() + x] * qAlpha(row[x]) / 255;
            row[x] = qRgba(qRed(row[x]), qGreen(row[x]), qBlue(row[x]), a);
        }
    }
    return out;
}

} // namespace mf
