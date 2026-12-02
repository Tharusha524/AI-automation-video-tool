#pragma once
// File > Export Video: choose a preset (YouTube MP4, smaller 720p, HEVC, AV1,
// WebM, ProRes master, transparent overlay), resolution, quality, encoder,
// audio and where to save. Shows the length, frame count, estimated file size
// and any problem (no disk space, folder missing...) before exporting.

#include "Exporter.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace mf {

class AppSettings;

struct ExportPreset {
    QString id;
    QString label;
    VideoCodec codec;
    int shortSide = 0;      // 0 = project size; else scale so the short side has this many lines
    bool transparent = false;
    QString hint;
};
const QVector<ExportPreset>& exportPresets();

class ExportDialog : public QDialog {
    Q_OBJECT
public:
    // selection: time span of the selected clips (start >= end = none).
    ExportDialog(RenderContextPtr ctx, const QString& projectName, AppSettings& settings,
                 const QHash<QString, double>& bench, QWidget* parent = nullptr,
                 std::pair<Flicks, Flicks> selection = {0, 0});

    ExportSettings exportSettings() const;
    QString jobName() const;

    // For tests.
    bool selectPreset(const QString& id);
    // 0 whole timeline, 1 selected clips, 2 custom (seconds).
    void setRange(int mode, double fromSec = 0, double toSec = 0);
    void setOutputPath(const QString& path);
    QString problem() const { return m_problemText; }

    void accept() override;

private:
    void onPresetChanged();
    void refresh();
    void browse();
    QSize chosenSize() const;
    const ExportPreset& preset() const;

    RenderContextPtr m_ctx;
    AppSettings& m_settings;
    QHash<QString, double> m_bench;
    QComboBox* m_preset = nullptr;
    QLabel* m_presetHint = nullptr;
    QLineEdit* m_path = nullptr;
    QComboBox* m_size = nullptr;
    QComboBox* m_quality = nullptr;
    QComboBox* m_encoder = nullptr;
    QCheckBox* m_audio = nullptr;
    QComboBox* m_range = nullptr;
    QDoubleSpinBox* m_from = nullptr;
    QDoubleSpinBox* m_to = nullptr;
    std::pair<Flicks, Flicks> m_selection;
    QLabel* m_summary = nullptr;
    QLabel* m_problem = nullptr;
    QPushButton* m_ok = nullptr;
    QString m_problemText;
};

} // namespace mf
