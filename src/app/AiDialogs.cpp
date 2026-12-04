#include "AiDialogs.h"
#include <QTableWidget>
#include <QListWidget>
#include <QSpinBox>
#include <QPlainTextEdit>
#include <QCheckBox>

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
        item->setText(1, m.task == QLatin1String("subtitles")   ? tr("Subtitles")
                         : m.task == QLatin1String("translate") ? tr("Translation")
                         : m.task == QLatin1String("voice")     ? tr("Voice-over")
                         : m.task == QLatin1String("understand") ? tr("Smart clip choice")
                         : m.task == QLatin1String("faces")      ? tr("Faces")
                         : m.task == QLatin1String("people")     ? tr("People cut-out")
                         : m.task == QLatin1String("brain")      ? tr("Editing brain")
                         : m.task == QLatin1String("portrait")   ? tr("Animate a picture")
                         : m.task == QLatin1String("depth")      ? tr("Moving backgrounds, camera blur")
                                                                : tr("Background removal"));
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

// ================================================================ translation
QString languageName(const QString& code)
{
    static const QHash<QString, QString> names = {
        {"en", QObject::tr("English")},    {"si", QObject::tr("Sinhala")},    {"ta", QObject::tr("Tamil")},
        {"hi", QObject::tr("Hindi")},      {"es", QObject::tr("Spanish")},    {"fr", QObject::tr("French")},
        {"de", QObject::tr("German")},     {"pt", QObject::tr("Portuguese")}, {"ar", QObject::tr("Arabic")},
        {"zh", QObject::tr("Chinese")},    {"ja", QObject::tr("Japanese")},   {"ko", QObject::tr("Korean")},
        {"ru", QObject::tr("Russian")},    {"it", QObject::tr("Italian")},    {"ms", QObject::tr("Malay")},
        {"id", QObject::tr("Indonesian")}, {"th", QObject::tr("Thai")},       {"vi", QObject::tr("Vietnamese")},
        {"bn", QObject::tr("Bengali")},    {"ur", QObject::tr("Urdu")}};
    return names.value(code, code);
}

TranslateDialog::TranslateDialog(const QStringList& languages, const QString& sample, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Translate Subtitles"));
    setMinimumWidth(460);
    m_from = new QComboBox(this);
    m_to = new QComboBox(this);
    for (const QString& c : languages) {
        m_from->addItem(languageName(c), c);
        m_to->addItem(languageName(c), c);
    }
    // Guess the subtitles' language from their script.
    QString guess = QStringLiteral("en");
    for (QChar ch : sample) {
        const char16_t u = ch.unicode();
        if (u >= 0x0D80 && u <= 0x0DFF) { guess = QStringLiteral("si"); break; }
        if (u >= 0x0B80 && u <= 0x0BFF) { guess = QStringLiteral("ta"); break; }
        if (u >= 0x0900 && u <= 0x097F) { guess = QStringLiteral("hi"); break; }
    }
    m_from->setCurrentIndex(std::max(0, m_from->findData(guess)));
    m_to->setCurrentIndex(std::max(0, m_to->findData(guess == QLatin1String("en") ? QStringLiteral("si") : QStringLiteral("en"))));
    m_hide = new QCheckBox(tr("Hide the original subtitles"), this);
    m_hide->setChecked(true);
    auto* note = new QLabel(tr("Runs offline on this PC (about a second per line). The translation goes on a new "
                               "subtitle track with the same timing and style; check it before publishing."),
                            this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    auto* form = new QFormLayout;
    form->addRow(tr("From"), m_from);
    form->addRow(tr("To"), m_to);
    form->addRow(QString(), m_hide);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* ok = buttons->addButton(tr("Translate"), QDialogButtonBox::AcceptRole);
    auto check = [this, ok] { ok->setEnabled(m_from->currentData() != m_to->currentData() && m_from->count() > 0); };
    connect(m_from, &QComboBox::currentIndexChanged, this, check);
    connect(m_to, &QComboBox::currentIndexChanged, this, check);
    check();
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

QString TranslateDialog::from() const { return m_from->currentData().toString(); }
QString TranslateDialog::to() const { return m_to->currentData().toString(); }
bool TranslateDialog::hideOriginal() const { return m_hide->isChecked(); }

// ================================================================ voice-over
VoiceOverDialog::VoiceOverDialog(AppSettings& settings, const QString& text, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Sinhala Voice-over"));
    resize(560, 420);
    m_voice = new QComboBox(this);
    for (const AiModelInfo& m : aiModels()) {
        const QString p = settings.aiModelPath(m.id);
        if (m.task == QLatin1String("voice") && QFileInfo(p).isFile())
            m_voice->addItem(m.name, QFileInfo(p).absolutePath());
    }
    if (m_voice->count() == 0) {
        m_voice->addItem(tr("No voice set up: open Tools → AI Model Manager"));
        m_voice->setEnabled(false);
    }
    m_text = new QPlainTextEdit(text, this);
    m_text->setPlaceholderText(tr("Type or paste Sinhala text. Each sentence is read with a short pause."));
    m_speed = new QSpinBox(this);
    m_speed->setRange(50, 200);
    m_speed->setValue(100);
    m_speed->setSuffix(QStringLiteral(" %"));
    m_subs = new QCheckBox(tr("Also add the text as subtitles (timed to the voice)"), this);
    auto* note = new QLabel(tr("Runs offline. The voice reads Sinhala script; write numbers as words. The audio goes on "
                               "a new track at the playhead."),
                            this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    auto* form = new QFormLayout;
    form->addRow(tr("Voice"), m_voice);
    form->addRow(tr("Speed"), m_speed);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    QPushButton* ok = buttons->addButton(tr("Create Voice-over"), QDialogButtonBox::AcceptRole);
    auto check = [this, ok] { ok->setEnabled(hasVoice() && !m_text->toPlainText().trimmed().isEmpty()); };
    connect(m_text, &QPlainTextEdit::textChanged, this, check);
    check();
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(m_text, 1);
    layout->addWidget(m_subs);
    layout->addWidget(note);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

bool VoiceOverDialog::hasVoice() const { return m_voice->isEnabled(); }
QString VoiceOverDialog::voiceDir() const { return m_voice->currentData().toString(); }
QString VoiceOverDialog::text() const { return m_text->toPlainText(); }
double VoiceOverDialog::speed() const { return m_speed->value() / 100.0; }
bool VoiceOverDialog::addSubtitles() const { return m_subs->isChecked(); }

// ================================================================ story
StoryDialog::StoryDialog(const QVector<std::pair<QString, QString>>& items, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Story Order"));
    resize(520, 460);
    auto* intro = new QLabel(tr("The clips in story order: opening shot, people, action, reactions, details, ending. "
                                "Drag to change the order."),
                             this);
    intro->setWordWrap(true);
    m_list = new QListWidget(this);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    for (const auto& [id, text] : items) {
        auto* it = new QListWidgetItem(text, m_list);
        it->setData(Qt::UserRole, id);
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    buttons->addButton(tr("Use This Order"), QDialogButtonBox::AcceptRole);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_list, 1);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

QStringList StoryDialog::order() const
{
    QStringList ids;
    for (int i = 0; i < m_list->count(); ++i)
        ids << m_list->item(i)->data(Qt::UserRole).toString();
    return ids;
}

// ================================================================ glossary
GlossaryDialog::GlossaryDialog(const Glossary& g, int memoryEntries, QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Translation Glossary"));
    resize(560, 440);
    auto* intro = new QLabel(tr("Terms translated your way. Leave the translation empty to keep a word as it is "
                                "(names, brands). Your corrections of translated subtitles are remembered "
                                "automatically (%n line(s) so far).", nullptr, memoryEntries),
                             this);
    intro->setWordWrap(true);
    m_table = new QTableWidget(int(g.terms.size()), 2, this);
    m_table->setHorizontalHeaderLabels({tr("Term"), tr("Translation (empty = keep)")});
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    for (int r = 0; r < g.terms.size(); ++r) {
        m_table->setItem(r, 0, new QTableWidgetItem(g.terms[r].source));
        m_table->setItem(r, 1, new QTableWidgetItem(g.terms[r].target));
    }
    auto* add = new QPushButton(tr("Add"), this);
    auto* remove = new QPushButton(tr("Remove"), this);
    connect(add, &QPushButton::clicked, this, [this] {
        const int r = m_table->rowCount();
        m_table->insertRow(r);
        m_table->setItem(r, 0, new QTableWidgetItem);
        m_table->setItem(r, 1, new QTableWidgetItem);
        m_table->editItem(m_table->item(r, 0));
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (m_table->currentRow() >= 0)
            m_table->removeRow(m_table->currentRow());
    });
    auto* row = new QHBoxLayout;
    row->addWidget(add);
    row->addWidget(remove);
    row->addStretch(1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_table, 1);
    layout->addLayout(row);
    layout->addWidget(buttons);
}

Glossary GlossaryDialog::glossary() const
{
    Glossary g;
    for (int r = 0; r < m_table->rowCount(); ++r) {
        const QString s = m_table->item(r, 0) ? m_table->item(r, 0)->text().trimmed() : QString();
        if (!s.isEmpty())
            g.terms << GlossaryTerm{s, m_table->item(r, 1) ? m_table->item(r, 1)->text().trimmed() : QString(), {}, {}};
    }
    return g;
}

} // namespace mf
