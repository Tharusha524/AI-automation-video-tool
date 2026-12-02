#pragma once
// Tools > AI Model Manager and Tools > Generate Subtitles dialogs.

#include <QDialog>

class QComboBox;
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
