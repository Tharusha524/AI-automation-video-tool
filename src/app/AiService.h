#pragma once
// Optional AI: the plugin (MotionForgeAI.dll, loaded at run time) and the
// models it can use. The app never requires either: without the plugin or a
// model the AI commands explain what is missing and everything else works.

#include "Subtitles.h"

#include <QImage>
#include <QLibrary>
#include <QString>
#include <QVector>

#include <atomic>
#include <functional>
#include <vector>

struct MfAiApi;

namespace mf {

class AppSettings;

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

class AiService {
public:
    // pluginPath empty = MotionForgeAI.dll next to the executable.
    explicit AiService(const QString& pluginPath = {});

    bool available();           // loads the plugin on first use
    QString status();           // human readable (versions, or why it's off)

    struct Transcript {
        bool ok = false;
        bool cancelled = false;
        QString error;
        QString language;
        QVector<SubtitleSegment> segments; // times relative to the audio start
    };
    Transcript transcribe(const QString& modelPath, const std::vector<float>& samples16kMono, const QString& language,
                          const std::function<void(int)>& progress = {}, const std::atomic<bool>* cancel = nullptr,
                          int maxCharsPerLine = 42);
    // Image with the background made transparent (ARGB32); null on error.
    QImage removeBackground(const QString& modelPath, const QImage& image, QString* error = nullptr);

private:
    QString m_path;
    QLibrary m_lib;
    const MfAiApi* m_api = nullptr;
    bool m_tried = false;
    QString m_error;
};

} // namespace mf
