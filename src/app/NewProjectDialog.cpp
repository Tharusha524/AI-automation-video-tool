#include "NewProjectDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>

namespace mf {

QList<NewProjectDialog::Preset> NewProjectDialog::presets()
{
    return {
        {tr("Full HD 1080p (16:9) — 1920×1080"), 1920, 1080},
        {tr("HD 720p (16:9) — 1280×720"), 1280, 720},
        {tr("Vertical 9:16 (Reels, Shorts, TikTok) — 1080×1920"), 1080, 1920},
        {tr("Square 1:1 (Instagram post) — 1080×1080"), 1080, 1080},
        {tr("Portrait 4:5 (Instagram feed) — 1080×1350"), 1080, 1350},
        {tr("QHD 1440p (16:9) — 2560×1440"), 2560, 1440},
        {tr("4K UHD (16:9) — 3840×2160 (slow on this PC)"), 3840, 2160},
    };
}

QList<std::pair<QString, Rational>> NewProjectDialog::frameRates()
{
    return {
        {QStringLiteral("24"), {24, 1}},       {QStringLiteral("25"), {25, 1}},
        {QStringLiteral("30"), {30, 1}},       {QStringLiteral("50"), {50, 1}},
        {QStringLiteral("60"), {60, 1}},       {QStringLiteral("23.976"), {24000, 1001}},
        {QStringLiteral("29.97"), {30000, 1001}},
    };
}

QString NewProjectDialog::sanitizeFileName(const QString& name)
{
    QString s = name.trimmed();
    s.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*\x00-\x1F])")), QStringLiteral("_"));
    while (s.endsWith(QLatin1Char('.')) || s.endsWith(QLatin1Char(' ')))
        s.chop(1);
    return s.isEmpty() ? QStringLiteral("Untitled") : s;
}

QString NewProjectDialog::uniqueFilePath(const QString& folder, const QString& name)
{
    const QString base = sanitizeFileName(name);
    QString path = QDir(folder).filePath(base + QStringLiteral(".mfproj"));
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = QDir(folder).filePath(QStringLiteral("%1 (%2).mfproj").arg(base).arg(n));
    return QDir::cleanPath(path);
}

NewProjectDialog::NewProjectDialog(const QString& defaultFolder, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("New Project"));
    setMinimumWidth(520);

    m_name = new QLineEdit(tr("My Video"), this);
    m_name->selectAll();
    m_folder = new QLineEdit(QDir::toNativeSeparators(defaultFolder), this);
    auto* browse = new QPushButton(tr("Browse…"), this);
    auto* folderRow = new QHBoxLayout;
    folderRow->addWidget(m_folder, 1);
    folderRow->addWidget(browse);

    m_preset = new QComboBox(this);
    for (const Preset& p : presets())
        m_preset->addItem(p.label);
    m_fps = new QComboBox(this);
    for (const auto& [label, r] : frameRates())
        m_fps->addItem(label + QStringLiteral(" fps"));
    m_fps->setCurrentIndex(2); // 30 fps

    m_target = new QLabel(this);
    m_target->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    m_target->setWordWrap(true);

    auto* form = new QFormLayout;
    form->addRow(tr("Project name"), m_name);
    form->addRow(tr("Save in"), folderRow);
    form->addRow(tr("Canvas"), m_preset);
    form->addRow(tr("Frame rate"), m_fps);
    form->addRow(QString(), m_target);

    auto* box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = box->button(QDialogButtonBox::Ok);
    m_ok->setText(tr("Create"));
    m_ok->setProperty("primary", true);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(box);

    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_name, &QLineEdit::textChanged, this, &NewProjectDialog::validate);
    connect(m_folder, &QLineEdit::textChanged, this, &NewProjectDialog::validate);
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Choose Project Folder"), m_folder->text());
        if (!dir.isEmpty())
            m_folder->setText(QDir::toNativeSeparators(dir));
    });
    validate();
}

void NewProjectDialog::validate()
{
    const bool ok = !m_name->text().trimmed().isEmpty() && !m_folder->text().trimmed().isEmpty();
    m_ok->setEnabled(ok);
    m_target->setText(ok ? tr("Will be saved as: %1").arg(QDir::toNativeSeparators(filePath())) : QString());
}

ProjectSettings NewProjectDialog::projectSettings() const
{
    ProjectSettings s;
    s.name = m_name->text().trimmed();
    const Preset p = presets().value(m_preset->currentIndex(), presets().first());
    s.width = p.width;
    s.height = p.height;
    s.frameRate = frameRates().value(m_fps->currentIndex()).second;
    return s;
}

QString NewProjectDialog::filePath() const
{
    return uniqueFilePath(QDir::fromNativeSeparators(m_folder->text().trimmed()), m_name->text());
}

} // namespace mf
