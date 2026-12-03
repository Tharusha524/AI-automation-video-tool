#pragma once
// Optional AI: the plugin (MotionForgeAI.dll, loaded at run time) and the
// models it can use. The app never requires either: without the plugin or a
// model the AI commands explain what is missing and everything else works.

#include "Subtitles.h"
#include "SpeechText.h"
#include "TextTokenizers.h"

#include <QFuture>
#include <QHash>
#include <QImage>
#include <QRectF>
#include <QLibrary>
#include <QString>
#include <QVector>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

struct MfAiApi;

namespace mf {

class AppSettings;

struct DetectedFace {
    QRectF box;            // image pixels
    QPointF landmarks[5];  // eyes, nose tip, mouth corners
    float score = 0;
};

struct AiModelInfo {
    QString id;
    QString name;
    QString task;          // "subtitles" or "matte"
    QString fileName;      // file inside the model folder
    QString folderHint;    // usual folder name (for "Find models in folder")
    double approxMB = 0;
    QString license;
    bool commercialOk = true;
    QString note;          // shown in the Model Manager
};
const QVector<AiModelInfo>& aiModels();
const AiModelInfo* aiModel(const QString& id);
// Searches `folder` (recursively, 4 levels) for known models; id -> file.
QHash<QString, QString> findAiModels(const QString& folder);
// Configured model file for a task ("" if none is set up / the file is gone).
QString configuredModel(const AppSettings& settings, const QString& task, QString* modelId = nullptr);
// Models installed by the AI pack (<app>/ai-models) or put in the data
// folder's Models folder are set up automatically: only models that aren't
// set up yet (or whose file is gone), and only commercially usable ones.
// Returns the ids set up. folders: where to look (empty = those two).
QStringList autoConfigureModels(AppSettings& settings, const QStringList& folders = {});
// English pronunciation dictionary (built in; null if missing).
const EnglishPronouncer* englishPronouncer();

class AiService {
public:
    // pluginPath empty = MotionForgeAI.dll next to the executable.
    explicit AiService(const QString& pluginPath = {});
    ~AiService(); // frees the plugin's models

    bool available();           // loads the plugin on first use
    QString status();           // human readable (versions, or why it's off)

    struct Transcript {
        bool ok = false;
        bool cancelled = false;
        QString error;
        QString language;
        double languageSure = 0;           // 0..1, with language "detect" (only the language is found)
        QVector<SubtitleSegment> segments; // times relative to the audio start
    };
    Transcript transcribe(const QString& modelPath, const std::vector<float>& samples16kMono, const QString& language,
                          const std::function<void(int)>& progress = {}, const std::atomic<bool>* cancel = nullptr,
                          int maxCharsPerLine = 42);
    // Image with the background made transparent (ARGB32); null on error.
    QImage removeBackground(const QString& modelPath, const QImage& image, QString* error = nullptr);

    // Translation (M2M-100 folder with encoder.onnx, decoder.onnx, tokenizer.tsv).
    // Languages are ISO codes ("en", "si", "ta"...). Empty lines stay empty.
    struct Translation {
        bool ok = false;
        bool cancelled = false;
        QString error;
        QStringList lines;
    };
    Translation translate(const QString& modelDir, const QStringList& lines, const QString& from, const QString& to,
                          const std::function<void(int)>& progress = {}, const std::atomic<bool>* cancel = nullptr);
    // Language codes the translation model knows (empty if it can't be read).
    QStringList translationLanguages(const QString& modelDir);

    // Text to speech with a VITS voice folder (model.onnx + voice.json).
    // speed: 1 = normal, 1.2 = 20 % faster.
    struct Speech {
        bool ok = false;
        bool cancelled = false;
        QString error;
        std::vector<float> samples; // mono
        int sampleRate = 22050;
        QVector<SubtitleSegment> lines; // each spoken sentence and when (from the start of the audio)
    };
    Speech speak(const QString& voiceDir, const QString& text, double speed = 1.0,
                 const std::function<void(int)>& progress = {}, const std::atomic<bool>* cancel = nullptr);
    // Loads a model in the background so its first use is quick. task: an
    // AiModelInfo task ("understand", "faces", "people", "matte", "translate",
    // "voice", "subtitles"); path: the model file (voice / translation: any file
    // in its folder). Thread-safe (only plugin calls).
    QFuture<void> warmUp(const QString& task, const QString& path);
    // In the background: load the language model and read these instructions
    // now, so a request with them later starts at once.
    QFuture<void> prepareChat(const QString& modelPath, const QString& system);
    // Frees the models the plugin keeps loaded (0.2-2 GB); called after each AI task.
    void releaseModels();
    // CLIP (folder with vision_model_quantized.onnx, text_model_quantized.onnx,
    // vocab.json, merges.txt): what a picture shows, as a unit-length vector
    // that can be compared with other pictures or with text.
    QVector<float> clipImageEmbedding(const QString& clipDir, const QImage& image, QString* error = nullptr);
    QVector<float> clipTextEmbedding(const QString& clipDir, const QString& text, QString* error = nullptr);
    bool supportsClip();
    // Faces (YuNet face_detection_yunet_2023mar.onnx).
    QVector<DetectedFace> detectFaces(const QString& modelPath, const QImage& image, float threshold = 0.6f,
                                      QString* error = nullptr);
    // People cut-out (PP-HumanSeg): alpha mask (Grayscale8, image size),
    // edges refined on the full-size picture. People only, not objects.
    QImage segmentPeople(const QString& modelPath, const QImage& image, QString* error = nullptr);
    // How much a face (crop) smiles, 0..1 (CLIP; a ranking hint, not a reading of feelings).
    double smileScore(const QString& clipDir, const QImage& faceCrop);
    bool supportsTranslation(); // plugin version 2 or newer
    bool supportsSpeech();
    // The editing "brain": a small language model (GGUF, e.g. Qwen3.5-4B)
    // answers one request. grammar (GBNF) can force the answer's form (JSON).
    // Empty on error (error set). Blocks: call it from a worker thread.
    QString chat(const QString& modelPath, const QString& system, const QString& user, const QString& grammar = {},
                 int maxTokens = 512, QString* error = nullptr, const std::atomic<bool>* cancel = nullptr);
    bool supportsChat(); // plugin version 3, built with llama.cpp

    // Any ONNX model with float inputs (plugin version 4): inputs by name
    // (an empty name = the model's input at that position), every output
    // by name. Empty on failure.
    struct Tensor {
        QString name;
        const float* data = nullptr;
        QVector<long long> shape;
    };
    bool supportsTensors();
    // Where the brain keeps the instructions it has read (plugin version 5),
    // so they load in about a second next time. Empty: not kept.
    void setChatStateDir(const QString& dir);
    QHash<QString, std::vector<float>> runTensors(const QString& modelPath, const QVector<Tensor>& inputs,
                                                  QString* error = nullptr);

private:
    std::unique_ptr<SentencePieceBpe> m_tokenizer;
    QString m_tokenizerPath;
    std::unique_ptr<VitsVoice> m_voice;
    std::unique_ptr<ClipBpe> m_clipTokenizer;
    QVector<QVector<float>> m_smileText;
    QString m_smileDir;
    QString m_clipTokenizerDir;
    QString m_voicePath;

private:
    QString m_path;
    QLibrary m_lib;
    const MfAiApi* m_api = nullptr;
    bool m_tried = false;
    QString m_error;
};

} // namespace mf
