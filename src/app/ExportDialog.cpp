#include "ExportDialog.h"

#include "AppSettings.h"
#include "NewProjectDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStorageInfo>
#include <QToolButton>
#include <QVBoxLayout>

namespace mf {

const QVector<ExportPreset>& exportPresets()
{
    static const QVector<ExportPreset> p = {
        {"mp4", QObject::tr("MP4 (H.264): YouTube, social media, any player"), VideoCodec::H264, 0, false,
         QObject::tr("Plays everywhere. Best default.")},
        {"mp4-720", QObject::tr("MP4 (H.264) 720p: smaller file for sharing"), VideoCodec::H264, 720, false,
         QObject::tr("Quick to upload and send (e.g. WhatsApp).")},
        {"mp4-4k", QObject::tr("MP4 (H.264) 4K"), VideoCodec::H264, 2160, false,
         QObject::tr("Upscaled to 4K. Slow to export on this PC.")},
        {"hevc", QObject::tr("MP4 (H.265 / HEVC): same quality, smaller file"), VideoCodec::HEVC, 0, false,
         QObject::tr("About 40% smaller than H.264. Plays on phones, TVs and VLC; the Windows 10 player may need "
                     "Microsoft's HEVC Video Extensions.")},
        {"av1", QObject::tr("MP4 (AV1): smallest file"), VideoCodec::AV1, 0, false,
         QObject::tr("Smallest files; YouTube and browsers play it. Slower to export.")},
        {"webm", QObject::tr("WebM (VP9): for websites"), VideoCodec::VP9, 0, false,
         QObject::tr("Open web format for HTML5 video.")},
        {"prores", QObject::tr("ProRes 422 HQ (.mov): master for other editors"), VideoCodec::ProRes, 0, false,
         QObject::tr("Near-lossless, very large files. For Premiere, Resolve, Final Cut.")},
        {"alpha-prores", QObject::tr("Transparent overlay: ProRes 4444 (.mov)"), VideoCodec::ProRes, 0, true,
         QObject::tr("Keeps transparency (no black background), e.g. a logo or lower third to place over other video.")},
        {"alpha-webm", QObject::tr("Transparent overlay: WebM (VP9 with alpha)"), VideoCodec::VP9, 0, true,
         QObject::tr("Small file with transparency, for websites and some editors.")},
    };
    return p;
}

ExportDialog::ExportDialog(RenderContextPtr ctx, const QString& projectName, AppSettings& settings,
                           const QHash<QString, double>& bench, QWidget* parent, std::pair<Flicks, Flicks> selection)
    : QDialog(parent), m_ctx(std::move(ctx)), m_settings(settings), m_bench(bench), m_selection(selection)
{
    setWindowTitle(tr("Export Video"));
    setMinimumWidth(620);

    m_preset = new QComboBox(this);
    for (const ExportPreset& p : exportPresets())
        m_preset->addItem(p.label, p.id);
    m_presetHint = new QLabel(this);
    m_presetHint->setWordWrap(true);
    m_presetHint->setStyleSheet(QStringLiteral("color:#8b8e95;"));

    m_path = new QLineEdit(this);
    auto* browse = new QToolButton(this);
    browse->setText(tr("Browse…"));
    auto* pathRow = new QHBoxLayout;
    pathRow->addWidget(m_path, 1);
    pathRow->addWidget(browse);

    m_size = new QComboBox(this);
    m_quality = new QComboBox(this);
    m_quality->addItem(tr("High (recommended)"), 2);
    m_quality->addItem(tr("Balanced"), 1);
    m_quality->addItem(tr("Small file"), 0);
    m_encoder = new QComboBox(this);
    m_audio = new QCheckBox(tr("Include sound"), this);
    m_audio->setChecked(true);
    // Range: whole timeline, the selected clips, or custom times.
    const double total = time::toSeconds(m_ctx->timeline.duration);
    m_range = new QComboBox(this);
    m_range->addItem(tr("Whole timeline (%1 s)").arg(total, 0, 'f', 1), 0);
    if (m_selection.second > m_selection.first)
        m_range->addItem(tr("Selected clips (%1 – %2 s)")
                             .arg(time::toSeconds(m_selection.first), 0, 'f', 1)
                             .arg(time::toSeconds(m_selection.second), 0, 'f', 1), 1);
    m_range->addItem(tr("Custom"), 2);
    m_from = new QDoubleSpinBox(this);
    m_to = new QDoubleSpinBox(this);
    for (QDoubleSpinBox* s : {m_from, m_to}) {
        s->setRange(0, total);
        s->setDecimals(2);
        s->setSingleStep(0.5);
        s->setSuffix(tr(" s"));
        s->setKeyboardTracking(false);
    }
    m_to->setValue(total);
    auto* rangeRow = new QHBoxLayout;
    rangeRow->addWidget(m_range, 1);
    rangeRow->addWidget(new QLabel(tr("from"), this));
    rangeRow->addWidget(m_from);
    rangeRow->addWidget(new QLabel(tr("to"), this));
    rangeRow->addWidget(m_to);

    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    m_problem = new QLabel(this);
    m_problem->setWordWrap(true);
    m_problem->setStyleSheet(QStringLiteral("color:#ff8a65;"));

    auto* form = new QFormLayout;
    form->addRow(tr("Format"), m_preset);
    form->addRow(QString(), m_presetHint);
    form->addRow(tr("Save as"), pathRow);
    form->addRow(tr("Resolution"), m_size);
    form->addRow(tr("Quality"), m_quality);
    form->addRow(tr("Encoder"), m_encoder);
    form->addRow(tr("Audio"), m_audio);
    form->addRow(tr("Range"), rangeRow);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_ok = buttons->addButton(tr("Export"), QDialogButtonBox::AcceptRole);
    m_ok->setProperty("primary", true);
    m_ok->setToolTip(tr("Adds the export to the Render Queue. You can keep editing while it renders."));

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_summary);
    layout->addWidget(m_problem);
    layout->addWidget(buttons);

    // Defaults: last preset and quality; file named after the project in Renders.
    const int last = m_preset->findData(m_settings.lastExportPreset());
    m_preset->setCurrentIndex(std::max(0, last));
    m_quality->setCurrentIndex(std::max(0, m_quality->findData(m_settings.exportQuality())));
    const QString base = NewProjectDialog::sanitizeFileName(projectName.isEmpty() ? tr("Video") : projectName);
    m_path->setText(QDir::toNativeSeparators(
        QDir(m_settings.folder(Folder::Renders)).filePath(base + QLatin1Char('.') + fileExtension(preset().codec))));
    onPresetChanged();

    connect(m_preset, &QComboBox::currentIndexChanged, this, &ExportDialog::onPresetChanged);
    for (QComboBox* c : {m_size, m_quality, m_encoder})
        connect(c, &QComboBox::currentIndexChanged, this, &ExportDialog::refresh);
    connect(m_audio, &QCheckBox::toggled, this, &ExportDialog::refresh);
    connect(m_range, &QComboBox::currentIndexChanged, this, &ExportDialog::refresh);
    connect(m_from, &QDoubleSpinBox::valueChanged, this, &ExportDialog::refresh);
    connect(m_to, &QDoubleSpinBox::valueChanged, this, &ExportDialog::refresh);
    connect(m_path, &QLineEdit::textChanged, this, &ExportDialog::refresh);
    connect(browse, &QToolButton::clicked, this, &ExportDialog::browse);
    connect(buttons, &QDialogButtonBox::accepted, this, &ExportDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

const ExportPreset& ExportDialog::preset() const
{
    const QVector<ExportPreset>& all = exportPresets();
    const int i = std::clamp(m_preset->currentIndex(), 0, int(all.size()) - 1);
    return all[i];
}

bool ExportDialog::selectPreset(const QString& id)
{
    const int i = m_preset->findData(id);
    if (i < 0)
        return false;
    m_preset->setCurrentIndex(i);
    return true;
}

void ExportDialog::setOutputPath(const QString& path) { m_path->setText(QDir::toNativeSeparators(path)); }

void ExportDialog::onPresetChanged()
{
    const ExportPreset& p = preset();
    m_presetHint->setText(p.hint);

    // Resolution choices: project size, or scaled so the short side has N lines.
    const QSize canvas = m_ctx->canvas;
    m_size->blockSignals(true);
    m_size->clear();
    auto scaled = [&](int shortSide) {
        const double k = double(shortSide) / std::min(canvas.width(), canvas.height());
        return QSize(int(std::lround(canvas.width() * k)) & ~1, int(std::lround(canvas.height() * k)) & ~1);
    };
    m_size->addItem(tr("Project size — %1×%2").arg(canvas.width()).arg(canvas.height()), canvas);
    for (int s : {2160, 1440, 1080, 720, 540}) {
        const QSize z = scaled(s);
        if (z != canvas)
            m_size->addItem(QStringLiteral("%1p — %2×%3").arg(s).arg(z.width()).arg(z.height()), z);
    }
    if (p.shortSide > 0)
        m_size->setCurrentIndex(std::max(0, m_size->findData(scaled(p.shortSide))));
    m_size->blockSignals(false);

    // Encoders for this codec, fastest measured first.
    m_encoder->blockSignals(true);
    m_encoder->clear();
    const QStringList order = encoderOrder(p.codec, m_bench);
    QString autoText = tr("Automatic");
    for (const QString& n : order) {
        const EncoderInfo* e = encoderInfo(n);
        if (!e || (p.transparent && !e->alpha))
            continue;
        if (autoText == tr("Automatic")) {
            const double fps = m_bench.value(n, 0);
            autoText = fps > 0 ? tr("Automatic (fastest here: %1, %2 fps at 1080p)").arg(e->label).arg(fps, 0, 'f', 0)
                               : tr("Automatic (tested on the first export)");
        }
    }
    m_encoder->addItem(autoText, QString());
    for (const QString& n : order) {
        const EncoderInfo* e = encoderInfo(n);
        if (!e || (p.transparent && !e->alpha))
            continue;
        const double fps = m_bench.value(n, 0);
        const QString speed = fps > 0 ? tr("%1 fps").arg(fps, 0, 'f', 0) : fps < 0 ? tr("not working on this PC") : tr("not tested");
        m_encoder->addItem(QStringLiteral("%1 — %2").arg(e->label, speed), n);
    }
    m_encoder->blockSignals(false);

    // File extension follows the format.
    QFileInfo fi(QDir::fromNativeSeparators(m_path->text()));
    if (!fi.fileName().isEmpty())
        m_path->setText(QDir::toNativeSeparators(fi.dir().filePath(fi.completeBaseName() + QLatin1Char('.') +
                                                                   fileExtension(p.codec))));
    refresh();
}

QSize ExportDialog::chosenSize() const { return m_size->currentData().toSize(); }

ExportSettings ExportDialog::exportSettings() const
{
    ExportSettings s;
    const ExportPreset& p = preset();
    s.codec = p.codec;
    s.transparent = p.transparent;
    s.outputPath = QDir::fromNativeSeparators(m_path->text().trimmed());
    s.size = chosenSize();
    s.quality = m_quality->currentData().toInt();
    s.encoder = m_encoder->currentData().toString();
    s.audio = m_audio->isChecked();
    switch (m_range->currentData().toInt()) {
    case 1:
        s.start = m_selection.first;
        s.end = m_selection.second;
        break;
    case 2:
        s.start = time::fromSeconds(m_from->value());
        s.end = time::fromSeconds(std::max(m_from->value(), m_to->value()));
        break;
    default:
        break; // whole timeline
    }
    return s;
}

QString ExportDialog::jobName() const { return QFileInfo(QDir::fromNativeSeparators(m_path->text())).fileName(); }

void ExportDialog::setRange(int mode, double fromSec, double toSec)
{
    m_range->setCurrentIndex(std::max(0, m_range->findData(mode)));
    if (mode == 2) {
        m_from->setValue(fromSec);
        m_to->setValue(toSec);
    }
    refresh();
}

void ExportDialog::refresh()
{
    const bool custom = m_range->currentData().toInt() == 2;
    m_from->setEnabled(custom);
    m_to->setEnabled(custom);
    const ExportSettings s = exportSettings();
    const int frames = exportFrameCount(*m_ctx, s);
    const double sec = frames / std::max(1.0, m_ctx->fps.toDouble());
    const qint64 bytes = estimateExportBytes(*m_ctx, s);
    const QSize size = exportSize(*m_ctx, s);
    QString text = tr("%1×%2 · %3 fps · %4 s (%5 frames) · about %6 MB")
                       .arg(size.width())
                       .arg(size.height())
                       .arg(m_ctx->fps.toDouble(), 0, 'f', m_ctx->fps.den == 1 ? 0 : 3)
                       .arg(sec, 0, 'f', 1)
                       .arg(frames)
                       .arg(std::max<qint64>(1, bytes >> 20));
    const QStorageInfo disk(QFileInfo(s.outputPath).absolutePath());
    if (disk.isValid())
        text += tr(" · %1 GB free on %2").arg(double(disk.bytesAvailable()) / (1 << 30), 0, 'f', 1).arg(disk.rootPath());
    m_summary->setText(text);
    m_problemText = exportProblem(*m_ctx, s);
    if (m_problemText.isEmpty() && QFileInfo(s.outputPath).suffix().compare(fileExtension(s.codec), Qt::CaseInsensitive) != 0)
        m_problemText = tr("The file name should end with .%1 for this format.").arg(fileExtension(s.codec));
    m_problem->setText(m_problemText);
    m_ok->setEnabled(m_problemText.isEmpty());
}

void ExportDialog::browse()
{
    const ExportPreset& p = preset();
    const QString ext = fileExtension(p.codec);
    const QString file = QFileDialog::getSaveFileName(this, tr("Export Video As"), QDir::fromNativeSeparators(m_path->text()),
                                                      tr("%1 video (*.%2)").arg(ext.toUpper(), ext), nullptr,
                                                      QFileDialog::DontConfirmOverwrite);
    if (!file.isEmpty())
        m_path->setText(QDir::toNativeSeparators(file));
}

void ExportDialog::accept()
{
    refresh();
    if (!m_problemText.isEmpty())
        return;
    const QString path = exportSettings().outputPath;
    if (QFileInfo::exists(path) &&
        QMessageBox::question(this, tr("Replace File?"),
                              tr("%1 already exists. Replace it when the export finishes?\n\n"
                                 "(The old file stays untouched until the new one is complete.)")
                                  .arg(QFileInfo(path).fileName())) != QMessageBox::Yes)
        return;
    m_settings.setLastExportPreset(preset().id);
    m_settings.setExportQuality(m_quality->currentData().toInt());
    QDialog::accept();
}

} // namespace mf
