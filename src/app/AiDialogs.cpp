#include "AiDialogs.h"

#include "AiService.h"
#include "AppSettings.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace mf {

ModelManagerDialog::ModelManagerDialog(AppSettings& settings, AiService& ai, QWidget* parent)
    : QDialog(parent), m_settings(settings), m_ai(ai)
{
    setWindowTitle(tr("AI Model Manager"));
    resize(900, 460);
    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    auto* intro = new QLabel(tr("AI features are optional and run fully offline. Models are never bundled or downloaded "
                                "automatically: point MotionForge to model files you have. Each model's license is "
                                "shown before it is enabled."),
                             this);
    intro->setWordWrap(true);
    intro->setStyleSheet(QStringLiteral("color:#a3a6ad;"));
    m_list = new QTreeWidget(this);
    m_list->setColumnCount(5);
    m_list->setHeaderLabels({tr("Model"), tr("Used for"), tr("Size"), tr("License"), tr("Status")});
    m_list->setRootIsDecorated(false);
    m_list->header()->setSectionResizeMode(4, QHeaderView::Stretch);
    m_list->setColumnWidth(0, 220);
    m_list->setColumnWidth(1, 140);
    m_list->setColumnWidth(2, 70);
    m_list->setColumnWidth(3, 190);
    auto* find = new QPushButton(tr("Find Models in Folder…"), this);
    auto* locate = new QPushButton(tr("Locate File…"), this);
    auto* remove = new QPushButton(tr("Stop Using"), this);
    auto* close = new QPushButton(tr("Close"), this);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(find);
    buttons->addWidget(locate);
    buttons->addWidget(remove);
    buttons->addStretch(1);
    buttons->addWidget(close);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_status);
    layout->addWidget(intro);
    layout->addWidget(m_list, 1);
    layout->addLayout(buttons);

    auto selectedId = [this] {
        const auto sel = m_list->selectedItems();
        return sel.isEmpty() ? QString() : sel.first()->data(0, Qt::UserRole).toString();
    };
    connect(find, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, tr("Folder With AI Models"), QStringLiteral("D:/"));
        if (dir.isEmpty())
            return;
        const QHash<QString, QString> found = findAiModels(dir);
        if (found.isEmpty()) {
            QMessageBox::information(this, tr("No Models Found"),
                                     tr("No supported models were found in %1.").arg(QDir::toNativeSeparators(dir)));
            return;
        }
        useModels(found, true);
    });
    connect(locate, &QPushButton::clicked, this, [this, selectedId] {
        const AiModelInfo* m = aiModel(selectedId());
        if (!m)
            return;
        const QString f = QFileDialog::getOpenFileName(this, tr("Locate %1").arg(m->name), QStringLiteral("D:/"),
                                                       tr("%1 (%1)").arg(m->fileName) + QStringLiteral(";;") + tr("All files (*)"));
        if (!f.isEmpty())
            useModels({{m->id, f}}, true);
    });
    connect(remove, &QPushButton::clicked, this, [this, selectedId] {
        m_settings.setAiModelPath(selectedId(), {});
        refresh();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    refresh();
}

int ModelManagerDialog::useModels(const QHash<QString, QString>& found, bool confirm)
{
    if (confirm) {
        QString text = tr("Use these models?\n\n");
        bool restricted = false;
        for (auto it = found.cbegin(); it != found.cend(); ++it)
            if (const AiModelInfo* m = aiModel(it.key())) {
                text += QStringLiteral("• %1: %2%3\n  %4\n").arg(m->name, m->license,
                                                                 m->commercialOk ? QString() : tr("  ⚠ personal use only"),
                                                                 QDir::toNativeSeparators(it.value()));
                restricted = restricted || !m->commercialOk;
            }
        if (restricted)
            text += tr("\nModels marked ⚠ must not be used for commercial work until their license is verified.");
        if (QMessageBox::question(this, tr("Model Licenses"), text) != QMessageBox::Yes)
            return 0;
    }
    int n = 0;
    for (auto it = found.cbegin(); it != found.cend(); ++it)
        if (aiModel(it.key())) {
            m_settings.setAiModelPath(it.key(), QDir::cleanPath(it.value()));
            ++n;
        }
    refresh();
    return n;
}

void ModelManagerDialog::refresh()
{
    const bool ok = m_ai.available();
    m_status->setText((ok ? QStringLiteral("✔ ") : QStringLiteral("✖ ")) + m_ai.status());
    m_status->setStyleSheet(ok ? QStringLiteral("color:#81c784; font-weight:600;") : QStringLiteral("color:#ff8a65; font-weight:600;"));
    const QString keep = m_list->currentItem() ? m_list->currentItem()->data(0, Qt::UserRole).toString() : QString();
    m_list->clear();
    for (const AiModelInfo& m : aiModels()) {
        auto* item = new QTreeWidgetItem(m_list);
        item->setData(0, Qt::UserRole, m.id);
        item->setText(0, m.name);
        item->setToolTip(0, m.note);
        item->setText(1, m.task == QLatin1String("subtitles") ? tr("Subtitles") : tr("Background removal"));
        item->setText(2, m.approxMB >= 1000 ? QStringLiteral("%1 GB").arg(m.approxMB / 1024.0, 0, 'f', 1)
                                            : QStringLiteral("%1 MB").arg(m.approxMB));
        item->setText(3, m.commercialOk ? m.license : m.license + QStringLiteral(" ⚠"));
        item->setToolTip(3, m.note);
        const QString path = m_settings.aiModelPath(m.id);
        if (path.isEmpty())
            item->setText(4, tr("Not set up"));
        else if (!QFileInfo(path).isFile())
            item->setText(4, tr("Missing: %1").arg(QDir::toNativeSeparators(path)));
        else
            item->setText(4, tr("Ready · %1").arg(QDir::toNativeSeparators(path)));
        item->setForeground(4, path.isEmpty() ? QColor(0x8b, 0x8e, 0x95)
                               : QFileInfo(path).isFile() ? QColor(0x81, 0xc7, 0x84) : QColor(0xff, 0x8a, 0x65));
        if (m.id == keep)
            m_list->setCurrentItem(item);
    }
}

// ================================================================ subtitles
SubtitleDialog::SubtitleDialog(AppSettings& settings, bool hasSelection, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Generate Subtitles"));
    setMinimumWidth(520);
    m_model = new QComboBox(this);
    for (const AiModelInfo& m : aiModels()) {
        const QString p = settings.aiModelPath(m.id);
        if (m.task == QLatin1String("subtitles") && QFileInfo(p).isFile())
            m_model->addItem(m.commercialOk ? m.name : m.name + tr(" (personal use only)"), p);
    }
    m_language = new QComboBox(this);
    const QList<std::pair<QString, QString>> langs = {
        {tr("Detect automatically"), "auto"}, {tr("English"), "en"}, {tr("Sinhala"), "si"}, {tr("Tamil"), "ta"},
        {tr("Hindi"), "hi"}, {tr("Spanish"), "es"}, {tr("French"), "fr"}, {tr("German"), "de"},
        {tr("Portuguese"), "pt"}, {tr("Arabic"), "ar"}, {tr("Chinese"), "zh"}, {tr("Japanese"), "ja"}};
    for (const auto& [name, code] : langs)
        m_language->addItem(name, code);
    m_source = new QComboBox(this);
    m_source->addItem(tr("Whole timeline (everything you hear)"));
    if (hasSelection) {
        m_source->addItem(tr("Selected clips only (best when there is music)"));
        m_source->setCurrentIndex(1);
    }
    auto* note = new QLabel(tr("Runs offline on this PC. Each line becomes a text layer on a new \"Subtitles\" track "
                               "that you can edit, restyle or export as .srt."),
                            this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    auto* form = new QFormLayout;
    form->addRow(tr("Model"), m_model);
    form->addRow(tr("Language"), m_language);
    form->addRow(tr("Listen to"), m_source);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* ok = buttons->addButton(tr("Generate"), QDialogButtonBox::AcceptRole);
    ok->setEnabled(m_model->count() > 0);
    if (m_model->count() == 0) {
        m_model->addItem(tr("No Whisper model set up: open Tools → AI Model Manager"));
        m_model->setEnabled(false);
    }
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

bool SubtitleDialog::hasModel() const { return m_model->isEnabled(); }
QString SubtitleDialog::modelPath() const { return m_model->currentData().toString(); }
QString SubtitleDialog::language() const { return m_language->currentData().toString(); }
bool SubtitleDialog::selectedClipsOnly() const { return m_source->currentIndex() == 1; }

} // namespace mf
