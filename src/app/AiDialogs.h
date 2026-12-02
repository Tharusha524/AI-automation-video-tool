#pragma once

#include "TranslationPipeline.h"
// Tools > AI Model Manager and Tools > Generate Subtitles dialogs.

#include <QDialog>

class QCheckBox;
class QComboBox;
class QListWidget;
class QTableWidget;
class QPlainTextEdit;
class QSpinBox;
class QLabel;
class QTreeWidget;

namespace mf {

class AiService;
class AppSettings;

// Shows the plugin status and every supported model with its task, size,
// license and where it is; models are located (never downloaded) and their
// license is shown before they are enabled.
class ModelManagerDialog : public QDialog {
    Q_OBJECT
public:
    ModelManagerDialog(AppSettings& settings, AiService& ai, QWidget* parent = nullptr);
    void refresh();
    // Adopts found models (asks to confirm licenses when interactive).
    int useModels(const QHash<QString, QString>& found, bool confirm);

private:
    AppSettings& m_settings;
    AiService& m_ai;
    QLabel* m_status = nullptr;
    QTreeWidget* m_list = nullptr;
};

// Translate the subtitles on the timeline into another language.
class TranslateDialog : public QDialog {
    Q_OBJECT
public:
    // languages: codes the model knows; sample: some subtitle text (guesses the source language).
    TranslateDialog(const QStringList& languages, const QString& sample, QWidget* parent = nullptr);
    QString from() const;
    QString to() const;
    bool hideOriginal() const;

private:
    QComboBox* m_from = nullptr;
    QComboBox* m_to = nullptr;
    QCheckBox* m_hide = nullptr;
};

// Sinhala voice-over: text, voice, speed.
class VoiceOverDialog : public QDialog {
    Q_OBJECT
public:
    VoiceOverDialog(AppSettings& settings, const QString& text, QWidget* parent = nullptr);
    bool hasVoice() const;
    QString voiceDir() const;
    QString text() const;
    double speed() const;     // 1 = normal
    bool addSubtitles() const;

private:
    QComboBox* m_voice = nullptr;
    QPlainTextEdit* m_text = nullptr;
    QSpinBox* m_speed = nullptr;
    QCheckBox* m_subs = nullptr;
};

QString languageName(const QString& code);

// Translation glossary: terms with a fixed translation, or kept as they are
// (names, brands). Shows how many corrections the memory holds.
class GlossaryDialog : public QDialog {
    Q_OBJECT
public:
    GlossaryDialog(const Glossary& glossary, int memoryEntries, QWidget* parent = nullptr);
    Glossary glossary() const;

private:
    QTableWidget* m_table = nullptr;
};

// The planned story: clips with their roles; drag to change the order.
class StoryDialog : public QDialog {
    Q_OBJECT
public:
    // items: (media id, "Role — file name")
    StoryDialog(const QVector<std::pair<QString, QString>>& items, QWidget* parent = nullptr);
    QStringList order() const;

private:
    QListWidget* m_list = nullptr;
};

class SubtitleDialog : public QDialog {
    Q_OBJECT
public:
    SubtitleDialog(AppSettings& settings, bool hasSelection, QWidget* parent = nullptr);
    QString modelPath() const;
    QString language() const;       // "auto" or ISO code
    bool selectedClipsOnly() const;
    bool hasModel() const;

private:
    QComboBox* m_model = nullptr;
    QComboBox* m_language = nullptr;
    QComboBox* m_source = nullptr;
};

} // namespace mf
