#include "AiService.h"

#include "AiPluginApi.h"
#include "AppSettings.h"
#include "SpeechText.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QThread>

#include <algorithm>
#include <cmath>

// Q_INIT_RESOURCE must be used outside any namespace.
static void initTtsResources() { Q_INIT_RESOURCE(tts); }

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
         "Cuts out the main subject of a photo or video (people, products, animals)."},
        {"m2m100", "M2M-100 (translation)", "translate", "encoder.onnx", "m2m100", 755, "MIT (Meta M2M-100)", true,
         "Translates subtitles between 100 languages (English, Sinhala, Tamil, Hindi...)."},
        {"clip", "CLIP ViT-B/32 (smart clip choice)", "understand", "vision_model_quantized.onnx", "clip", 150,
         "MIT (OpenAI CLIP)", true, "Understands what clips show: best shot first, similar shots together, skips duplicates."},
        {"yunet", "YuNet face detector", "faces", "face_detection_yunet_2023mar.onnx", "yunet", 0.23,
         "MIT (Shiqi Yu, OpenCV Zoo)", true, "Finds faces: shots with people and smiles are preferred, crops keep faces in view."},
        {"voice-si-roshan", "Sinhala voice: Roshan (male)", "voice", "model.onnx", "voice-si-roshan", 109,
         "MPL-2.0 (Dialog/UoM SinhalaVITS)", true, "Reads Sinhala text aloud for voice-overs."},
        {"voice-si-sanuki", "Sinhala voice: Sanuki (female)", "voice", "model.onnx", "voice-si-sanuki", 109,
         "MPL-2.0 (Dialog/UoM SinhalaVITS)", true, "Reads Sinhala text aloud for voice-overs."},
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
            if (QFileInfo(f).isFile() && QFileInfo(f).size() > 100 * 1024) // (the face detector is 0.23 MB)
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
                if (api && api->version >= 1 && api->version <= MF_AI_API_VERSION) // older plugins: fewer features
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

AiService::~AiService() { releaseModels(); }

void AiService::releaseModels()
{
    if (m_api && m_api->version >= 2 && m_api->release)
        m_api->release();
}

const EnglishPronouncer* englishPronouncer()
{
    static EnglishPronouncer* pron = [] {
        initTtsResources();
        auto* p = new EnglishPronouncer;
        if (!p->load(QStringLiteral(":/tts/cmudict.dict")))
            qWarning("English pronunciation dictionary missing: English words are spelled out");
        return p;
    }();
    return pron->isLoaded() ? pron : nullptr;
}

bool AiService::supportsClip() { return available() && m_api->version >= 2 && m_api->runModel; }

namespace {
QVector<float> unitLength(const std::vector<float>& v)
{
    double n = 0;
    for (float x : v)
        n += double(x) * x;
    n = std::sqrt(std::max(n, 1e-12));
    QVector<float> out(qsizetype(v.size()));
    for (size_t i = 0; i < v.size(); ++i)
        out[qsizetype(i)] = float(v[i] / n);
    return out;
}
} // namespace

QVector<float> AiService::clipImageEmbedding(const QString& clipDir, const QImage& image, QString* error)
{
    if (!supportsClip()) {
        if (error) *error = available() ? QObject::tr("The AI plugin is too old. Please update it.") : m_error;
        return {};
    }
    if (image.isNull()) {
        if (error) *error = QObject::tr("No picture.");
        return {};
    }
    // CLIP input: shortest side 224, centre crop 224x224, CLIP's colour normalisation.
    constexpr int S = 224;
    const QImage scaled = image.scaled(S, S, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const QImage crop = scaled.copy((scaled.width() - S) / 2, (scaled.height() - S) / 2, S, S).convertToFormat(QImage::Format_RGB32);
    const float mean[3] = {0.48145466f, 0.4578275f, 0.40821073f}, sd[3] = {0.26862954f, 0.26130258f, 0.27577711f};
    std::vector<float> input(size_t(3) * S * S);
    for (int y = 0; y < S; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(crop.constScanLine(y));
        for (int x = 0; x < S; ++x) {
            const float c[3] = {qRed(row[x]) / 255.0f, qGreen(row[x]) / 255.0f, qBlue(row[x]) / 255.0f};
            for (int k = 0; k < 3; ++k)
                input[size_t(k) * S * S + size_t(y) * S + x] = (c[k] - mean[k]) / sd[k];
        }
    }
    const long long dims[4] = {1, 3, S, S};
    std::vector<float> out(1024);
    int n = 0;
    char err[512] = {};
    const QByteArray model = QDir::toNativeSeparators(QDir(clipDir).filePath(QStringLiteral("vision_model_quantized.onnx"))).toUtf8();
    if (m_api->runModel(model.constData(), 0, input.data(), dims, 4, out.data(), int(out.size()), &n,
                        std::max(1, QThread::idealThreadCount() / 2), err, int(sizeof(err))) != 0) {
        if (error) *error = QString::fromUtf8(err);
        return {};
    }
    out.resize(size_t(std::min(n, int(out.size()))));
    return unitLength(out);
}

QVector<float> AiService::clipTextEmbedding(const QString& clipDir, const QString& text, QString* error)
{
    if (!supportsClip()) {
        if (error) *error = available() ? QObject::tr("The AI plugin is too old. Please update it.") : m_error;
        return {};
    }
    if (!m_clipTokenizer || m_clipTokenizerDir != clipDir) {
        auto t = std::make_unique<ClipBpe>();
        QString e;
        if (!t->load(QDir(clipDir).filePath(QStringLiteral("vocab.json")), QDir(clipDir).filePath(QStringLiteral("merges.txt")), &e)) {
            if (error) *error = e;
            return {};
        }
        m_clipTokenizer = std::move(t);
        m_clipTokenizerDir = clipDir;
    }
    const QVector<qint64> ids = m_clipTokenizer->encode(text);
    const std::vector<long long> in(ids.begin(), ids.end());
    const long long dims[2] = {1, (long long)in.size()};
    std::vector<float> out(1024);
    int n = 0;
    char err[512] = {};
    const QByteArray model = QDir::toNativeSeparators(QDir(clipDir).filePath(QStringLiteral("text_model_quantized.onnx"))).toUtf8();
    if (m_api->runModel(model.constData(), 1, in.data(), dims, 2, out.data(), int(out.size()), &n,
                        std::max(1, QThread::idealThreadCount() / 2), err, int(sizeof(err))) != 0) {
        if (error) *error = QString::fromUtf8(err);
        return {};
    }
    out.resize(size_t(std::min(n, int(out.size()))));
    return unitLength(out);
}

QVector<DetectedFace> AiService::detectFaces(const QString& modelPath, const QImage& image, float threshold,
                                             QString* error)
{
    QVector<DetectedFace> faces;
    if (!supportsClip() || !m_api->runModelOutputs) { // version 2 plugin
        if (error) *error = available() ? QObject::tr("The AI plugin is too old. Please update it.") : m_error;
        return faces;
    }
    if (image.isNull())
        return faces;
    // The model sees a 640x640 picture: scale to fit, pad right / bottom.
    constexpr int S = 640;
    const double scale = std::min(double(S) / image.width(), double(S) / image.height());
    const QImage scaled = image.scaled(std::max(1, int(image.width() * scale)), std::max(1, int(image.height() * scale)),
                                       Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                              .convertToFormat(QImage::Format_RGB32);
    std::vector<float> input(size_t(3) * S * S, 0.0f);
    for (int y = 0; y < scaled.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(scaled.constScanLine(y));
        for (int x = 0; x < scaled.width(); ++x) { // BGR, 0..255 (as OpenCV feeds it)
            input[size_t(y) * S + x] = float(qBlue(row[x]));
            input[size_t(S) * S + size_t(y) * S + x] = float(qGreen(row[x]));
            input[size_t(2) * S * S + size_t(y) * S + x] = float(qRed(row[x]));
        }
    }
    QHash<QString, std::vector<float>> out;
    const long long dims[4] = {1, 3, S, S};
    char err[512] = {};
    const QByteArray model = QDir::toNativeSeparators(modelPath).toUtf8();
    if (m_api->runModelOutputs(
            model.constData(), input.data(), dims, 4,
            [](const char* name, const float* d, int n, void* u) {
                (*static_cast<QHash<QString, std::vector<float>>*>(u))[QString::fromUtf8(name)].assign(d, d + n);
            },
            &out, std::max(1, QThread::idealThreadCount() / 2), err, int(sizeof(err))) != 0) {
        if (error) *error = QString::fromUtf8(err);
        return faces;
    }
    // Decode (as OpenCV's FaceDetectorYN): per grid cell of strides 8/16/32,
    // score = sqrt(class * objectness), box centre / size, 5 landmarks.
    QVector<DetectedFace> cand;
    for (int stride : {8, 16, 32}) {
        const std::vector<float> cls = out.value(QStringLiteral("cls_%1").arg(stride));
        const std::vector<float> obj = out.value(QStringLiteral("obj_%1").arg(stride));
        const std::vector<float> bbox = out.value(QStringLiteral("bbox_%1").arg(stride));
        const std::vector<float> kps = out.value(QStringLiteral("kps_%1").arg(stride));
        const int cols = S / stride, rows = S / stride;
        const size_t cells = size_t(cols) * rows;
        if (cls.size() < cells || obj.size() < cells || bbox.size() < cells * 4 || kps.size() < cells * 10)
            continue;
        for (int r = 0; r < rows; ++r)
            for (int c = 0; c < cols; ++c) {
                const size_t i = size_t(r) * cols + c;
                const float score = std::sqrt(std::clamp(cls[i], 0.0f, 1.0f) * std::clamp(obj[i], 0.0f, 1.0f));
                if (score < threshold)
                    continue;
                const float cx = (c + bbox[i * 4]) * stride, cy = (r + bbox[i * 4 + 1]) * stride;
                const float w = std::exp(bbox[i * 4 + 2]) * stride, h = std::exp(bbox[i * 4 + 3]) * stride;
                DetectedFace f;
                f.box = QRectF((cx - w / 2) / scale, (cy - h / 2) / scale, w / scale, h / scale);
                for (int k = 0; k < 5; ++k)
                    f.landmarks[k] = QPointF((kps[i * 10 + 2 * k] + c) * stride / scale,
                                             (kps[i * 10 + 2 * k + 1] + r) * stride / scale);
                f.score = score;
                cand << f;
            }
    }
    // Overlapping detections of the same face: keep the best (IoU > 0.3).
    std::sort(cand.begin(), cand.end(), [](const DetectedFace& a, const DetectedFace& b) { return a.score > b.score; });
    for (const DetectedFace& f : cand) {
        bool keep = true;
        for (const DetectedFace& k : faces) {
            const QRectF inter = f.box.intersected(k.box);
            const double ia = inter.width() * inter.height();
            const double iou = ia / std::max(1e-9, f.box.width() * f.box.height() + k.box.width() * k.box.height() - ia);
            keep = keep && iou <= 0.3;
        }
        if (keep)
            faces << f;
    }
    return faces;
}

double AiService::smileScore(const QString& clipDir, const QImage& face)
{
    const QVector<float> img = clipImageEmbedding(clipDir, face);
    if (img.isEmpty())
        return 0;
    if (m_smileText.size() != 2 || m_smileDir != clipDir) {
        m_smileText = {clipTextEmbedding(clipDir, QStringLiteral("a photo of a smiling face")),
                       clipTextEmbedding(clipDir, QStringLiteral("a photo of a face with a neutral expression"))};
        m_smileDir = clipDir;
    }
    double d[2] = {0, 0};
    for (int i = 0; i < 2; ++i)
        for (qsizetype k = 0; k < img.size() && k < m_smileText[i].size(); ++k)
            d[i] += double(img[k]) * m_smileText[i][k];
    return 1.0 / (1.0 + std::exp(-100.0 * (d[0] - d[1])));
}

bool AiService::supportsTranslation() { return available() && m_api->version >= 2 && m_api->generate; }
bool AiService::supportsSpeech() { return available() && m_api->version >= 2 && m_api->synthesize; }

QStringList AiService::translationLanguages(const QString& modelDir)
{
    QStringList out;
    if (!m_tokenizer || m_tokenizerPath != modelDir) {
        auto tk = std::make_unique<SentencePieceBpe>();
        if (!tk->load(QDir(modelDir).filePath(QStringLiteral("tokenizer.tsv"))))
            return out;
        m_tokenizer = std::move(tk);
        m_tokenizerPath = modelDir;
    }
    for (const char* c : {"en", "si", "ta", "hi", "es", "fr", "de", "pt", "ar", "zh", "ja", "ko", "ru", "it", "ms", "id",
                          "th", "vi", "bn", "ur"})
        if (m_tokenizer->languageId(QString::fromLatin1(c)) >= 0)
            out << QString::fromLatin1(c);
    return out;
}

AiService::Translation AiService::translate(const QString& modelDir, const QStringList& lines, const QString& from,
                                            const QString& to, const std::function<void(int)>& progress,
                                            const std::atomic<bool>* cancel)
{
    Translation t;
    if (!supportsTranslation()) {
        t.error = available() ? QObject::tr("The AI plugin is too old for translation. Please update it.") : m_error;
        return t;
    }
    if (translationLanguages(modelDir).isEmpty() || !m_tokenizer) {
        t.error = QObject::tr("The translation model is incomplete (tokenizer.tsv is missing in %1).")
                      .arg(QDir::toNativeSeparators(modelDir));
        return t;
    }
    const qint64 src = m_tokenizer->languageId(from), dst = m_tokenizer->languageId(to);
    if (src < 0 || dst < 0) {
        t.error = QObject::tr("The translation model doesn't know this language.");
        return t;
    }
    const QByteArray dir = QDir::toNativeSeparators(modelDir).toUtf8();
    const int threads = std::max(1, QThread::idealThreadCount() / 2);
    for (int i = 0; i < lines.size(); ++i) {
        if (cancel && cancel->load()) {
            t.cancelled = true;
            return t;
        }
        const QString line = lines[i].trimmed();
        if (line.isEmpty()) {
            t.lines << QString();
            continue;
        }
        QVector<qint64> ids = m_tokenizer->encode(line);
        if (ids.size() > 250)
            ids.resize(250); // the model reads at most ~1000 characters at once
        std::vector<long long> in;
        in.reserve(size_t(ids.size()) + 2);
        in.push_back(src);
        for (qint64 id : ids)
            in.push_back(id);
        in.push_back(m_tokenizer->eos());
        const int maxOut = std::min(400, int(ids.size()) * 3 + 16);
        std::vector<long long> out(static_cast<size_t>(maxOut), 0);
        int n = 0;
        char err[512] = {};
        const int rc = m_api->generate(dir.constData(), in.data(), int(in.size()), m_tokenizer->decoderStart(), dst,
                                       m_tokenizer->eos(), maxOut, out.data(), &n, threads, nullptr, err, int(sizeof(err)));
        if (rc != 0) {
            t.error = QString::fromUtf8(err);
            return t;
        }
        t.lines << m_tokenizer->decode(QVector<qint64>(out.begin(), out.begin() + n));
        if (progress)
            progress(int(100.0 * (i + 1) / lines.size()));
    }
    t.ok = true;
    return t;
}

AiService::Speech AiService::speak(const QString& voiceDir, const QString& text, double speed,
                                   const std::function<void(int)>& progress, const std::atomic<bool>* cancel)
{
    Speech sp;
    if (!supportsSpeech()) {
        sp.error = available() ? QObject::tr("The AI plugin is too old for voice-overs. Please update it.") : m_error;
        return sp;
    }
    if (!m_voice || m_voicePath != voiceDir) {
        auto v = std::make_unique<VitsVoice>();
        QString e;
        if (!v->load(QDir(voiceDir).filePath(QStringLiteral("voice.json")), &e)) {
            sp.error = QObject::tr("The voice is incomplete: %1").arg(e);
            return sp;
        }
        m_voice = std::move(v);
        m_voicePath = voiceDir;
    }
    sp.sampleRate = m_voice->sampleRate();
    const QStringList sentences = VitsVoice::sentences(text);
    if (sentences.isEmpty()) {
        sp.error = QObject::tr("There is no text to read.");
        return sp;
    }
    const QByteArray model = QDir::toNativeSeparators(QDir(voiceDir).filePath(QStringLiteral("model.onnx"))).toUtf8();
    const int threads = std::max(1, QThread::idealThreadCount() / 2);
    const float length = float(m_voice->length() / std::clamp(speed, 0.5, 2.0));
    const size_t pause = size_t(sp.sampleRate * 0.35); // between sentences
    for (int i = 0; i < sentences.size(); ++i) {
        if (cancel && cancel->load()) {
            sp.cancelled = true;
            return sp;
        }
        // Numbers, money, dates, phones and English words become words the voice can say.
        const QString spoken = m_voice->language() == QLatin1String("si")
                                   ? normalizeForSinhalaVoice(sentences[i], englishPronouncer())
                                   : sentences[i];
        const QVector<qint64> ids = m_voice->ids(spoken);
        if (m_voice->letterCount(ids) == 0)
            continue; // nothing the voice can say (other scripts, emoji)
        const std::vector<long long> in(ids.begin(), ids.end());
        std::vector<float> audio;
        char err[512] = {};
        const int rc = m_api->synthesize(
            model.constData(), in.data(), int(in.size()), m_voice->noise(), length, m_voice->noiseWidth(),
            [](const float* s, int n, void* u) { static_cast<std::vector<float>*>(u)->assign(s, s + n); }, &audio,
            threads, err, int(sizeof(err)));
        if (rc != 0) {
            sp.error = QString::fromUtf8(err);
            return sp;
        }
        if (!sp.samples.empty())
            sp.samples.insert(sp.samples.end(), pause, 0.0f);
        const double start = double(sp.samples.size()) / sp.sampleRate;
        sp.samples.insert(sp.samples.end(), audio.begin(), audio.end());
        sp.lines.push_back({time::fromSeconds(start), time::fromSeconds(double(sp.samples.size()) / sp.sampleRate),
                            sentences[i]});
        if (progress)
            progress(int(100.0 * (i + 1) / sentences.size()));
    }
    if (sp.samples.empty()) {
        sp.error = QObject::tr("The voice can't read this text (it reads Sinhala and English words and numbers).");
        return sp;
    }
    // Gentle peak normalisation (-1 dBFS) so voice-overs have a usable level.
    float peak = 0;
    for (float v : sp.samples)
        peak = std::max(peak, std::abs(v));
    if (peak > 1e-4f) {
        const float g = 0.89f / peak;
        for (float& v : sp.samples)
            v *= g;
    }
    sp.ok = true;
    return sp;
}

} // namespace mf
