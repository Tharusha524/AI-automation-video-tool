#include "AutoEditDialog.h"

#include "TemplateWizard.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace mf {

AutoEditDialog::AutoEditDialog(QWidget* parent) : QDialog(parent)
{
    setWindowTitle(tr("Auto Edit"));
    setAcceptDrops(true);
    resize(620, 520);
    auto* intro = new QLabel(tr("Add your video clips and photos (and music, if you like) and click Auto Edit. "
                                "MotionForge looks at them, chooses a style, keeps the best moments, puts them in "
                                "order, cuts on the beat and adds transitions. Everything stays editable."),
                             this);
    intro->setWordWrap(true);
    m_list = new QListWidget(this);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    auto* add = new QPushButton(tr("Add Clips / Photos…"), this);
    auto* remove = new QPushButton(tr("Remove"), this);
    auto* listButtons = new QHBoxLayout;
    listButtons->addWidget(add);
    listButtons->addWidget(remove);
    listButtons->addStretch(1);
    m_music = new QLineEdit(this);
    m_music->setPlaceholderText(tr("Optional"));
    auto* musicBrowse = new QPushButton(tr("Browse…"), this);
    auto* musicRow = new QHBoxLayout;
    musicRow->addWidget(m_music, 1);
    musicRow->addWidget(musicBrowse);
    m_title = new QLineEdit(this);
    m_title->setPlaceholderText(tr("Optional, e.g. \"Kasun & Nimali's Wedding\""));
    m_format = new QComboBox(this);
    m_format->addItem(tr("Automatic"));
    m_format->addItem(tr("Landscape 16:9 (YouTube, TV)"));
    m_format->addItem(tr("Vertical 9:16 (Reels, TikTok, Shorts)"));
    auto* form = new QFormLayout;
    form->addRow(tr("Music"), musicRow);
    form->addRow(tr("Title"), m_title);
    form->addRow(tr("Format"), m_format);
    m_length = new QComboBox(this);
    m_length->addItem(tr("Automatic"));
    m_length->addItem(tr("Short (about 30 s)"));
    m_length->addItem(tr("Medium (about 60 s)"));
    m_length->addItem(tr("Full (everything worth keeping)"));
    m_length->setToolTip(tr("For talking videos: the best sentences are kept, in their order, until the length fits."));
    form->addRow(tr("Length of a talk"), m_length);
    m_speech = new QCheckBox(tr("Keep what people say (their voice; never cut in the middle of a word)"), this);
    m_speech->setChecked(true);
    m_captions = new QCheckBox(tr("Add captions from the speech"), this);
    m_captions->setChecked(true);
    connect(m_speech, &QCheckBox::toggled, m_captions, [this](bool on) { m_captions->setEnabled(on && m_speech->isEnabled()); });
    form->addRow(tr("Speech"), m_speech);
    form->addRow(QString(), m_captions);
    m_instructions = new QPlainTextEdit(this);
    m_instructions->setPlaceholderText(tr("Optional: tell it how to edit, in your own words. For example:\n"
                                          "30 seconds, vertical for TikTok, start with the part about the gym,\n"
                                          "yellow captions, blur the background, black and white, no music"));
    m_instructions->setTabChangesFocus(true);
    m_instructions->setFixedHeight(m_instructions->fontMetrics().lineSpacing() * 4 + 12);
    m_instructions->setToolTip(tr("Anything you don't say, Auto Edit chooses. Other words and languages are understood "
                                  "with the editing brain (AI Brain Pack)."));
    form->addRow(tr("Instructions"), m_instructions);
    m_show = new QCheckBox(tr("Show me how it edits (you can skip it any time)"), this);
    m_show->setChecked(true);
    form->addRow(QString(), m_show);
    auto* note = new QLabel(tr("The style, the best moments and the story order use the AI models when they are set up "
                               "(Tools → AI Model Manager); without them clips are chosen by picture quality."),
                            this);
    note->setWordWrap(true);
    note->setStyleSheet(QStringLiteral("color:#8b8e95;"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_go = buttons->addButton(tr("Auto Edit"), QDialogButtonBox::AcceptRole);
    m_go->setProperty("primary", true);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(intro);
    layout->addWidget(m_list, 1);
    layout->addLayout(listButtons);
    layout->addLayout(form);
    layout->addWidget(note);
    layout->addWidget(buttons);
    connect(add, &QPushButton::clicked, this, [this] {
        addFiles(QFileDialog::getOpenFileNames(this, tr("Add Clips / Photos"), QString(),
                                               tr("Videos and photos (*.mp4 *.mov *.mkv *.avi *.webm *.m4v *.jpg *.jpeg "
                                                  "*.png *.bmp *.webp *.heic);;All files (*)")));
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        qDeleteAll(m_list->selectedItems());
        update();
    });
    connect(musicBrowse, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Music"), QString(),
                                                       tr("Audio (*.mp3 *.wav *.m4a *.aac *.ogg *.flac);;All files (*)"));
        if (!f.isEmpty())
            m_music->setText(QDir::toNativeSeparators(f));
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    update();
}

void AutoEditDialog::addFiles(const QStringList& files)
{
    for (const QString& f : files) {
        const QFileInfo fi(f);
        if (!fi.isFile())
            continue;
        if (slotAcceptsFile(TemplateSlot::Type::Audio, f) && !slotAcceptsFile(TemplateSlot::Type::Media, f)) {
            m_music->setText(QDir::toNativeSeparators(f)); // a dropped song becomes the music
            continue;
        }
        if (!m_list->findItems(QDir::toNativeSeparators(f), Qt::MatchExactly).isEmpty())
            continue;
        m_list->addItem(QDir::toNativeSeparators(f));
    }
    update();
}

void AutoEditDialog::setShowEditing(bool on) { m_show->setChecked(on); }

void AutoEditDialog::setSpeechAvailable(bool available, const QString& why)
{
    m_speech->setEnabled(available);
    m_captions->setEnabled(available && m_speech->isChecked());
    if (!available) {
        m_speech->setChecked(false);
        m_captions->setChecked(false);
        m_speech->setToolTip(why);
        m_captions->setToolTip(why);
    }
}

void AutoEditDialog::update() { m_go->setEnabled(m_list->count() > 0); }

void AutoEditDialog::dragEnterEvent(QDragEnterEvent* e)
{
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void AutoEditDialog::dropEvent(QDropEvent* e)
{
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile())
            files << u.toLocalFile();
    addFiles(files);
}

AutoEditRequest AutoEditDialog::request() const
{
    AutoEditRequest r;
    for (int i = 0; i < m_list->count(); ++i)
        r.files << QDir::fromNativeSeparators(m_list->item(i)->text());
    r.music = QDir::fromNativeSeparators(m_music->text().trimmed());
    r.title = m_title->text().trimmed();
    r.format = m_format->currentIndex();
    r.showEditing = m_show->isChecked();
    r.speech = m_speech->isEnabled() && m_speech->isChecked();
    r.captions = r.speech && m_captions->isChecked();
    r.length = m_length->currentIndex();
    r.instructions = m_instructions->toPlainText().trimmed();
    return r;
}

} // namespace mf
