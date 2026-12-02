#include "TemplateWizard.h"

#include "MediaImporter.h"
#include "NewProjectDialog.h"
#include "Project.h"
#include "ThumbnailCache.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QPainter>
#include <QThread>
#include <QtConcurrent>

namespace mf {

namespace {

constexpr int kPathRole = Qt::UserRole;

QSet<MediaType> acceptedTypes(TemplateSlot::Type t)
{
    switch (t) {
    case TemplateSlot::Type::Image:
        return {MediaType::Image, MediaType::Vector};
    case TemplateSlot::Type::Audio:
        return {MediaType::Audio, MediaType::Video};
    default:
        return {MediaType::Image, MediaType::Vector, MediaType::Video};
    }
}

QString fileFilter(TemplateSlot::Type t)
{
    const QSet<MediaType> ok = acceptedTypes(t);
    QStringList patterns;
    for (const QString& pat : supportedMediaFilters()) {
        const QString suffix = pat.mid(pat.lastIndexOf(QLatin1Char('.')) + 1);
        if (ok.contains(mediaTypeFromExtension(suffix)))
            patterns << pat;
    }
    const QString label = t == TemplateSlot::Type::Image   ? QObject::tr("Images")
                          : t == TemplateSlot::Type::Audio ? QObject::tr("Music / audio")
                                                           : QObject::tr("Photos and videos");
    return QStringLiteral("%1 (%2);;%3 (*)").arg(label, patterns.join(QLatin1Char(' ')), QObject::tr("All files"));
}

// List that accepts files dropped from Explorer and reorders by drag.
class FileList : public QListWidget {
public:
    std::function<void(const QStringList&)> onFilesDropped;
    explicit FileList(QWidget* parent) : QListWidget(parent)
    {
        setDragDropMode(QAbstractItemView::InternalMove);
        setDefaultDropAction(Qt::MoveAction);
        setSelectionMode(QAbstractItemView::ExtendedSelection);
        setAcceptDrops(true);
    }

protected:
    void dragEnterEvent(QDragEnterEvent* e) override
    {
        if (e->mimeData()->hasUrls())
            e->acceptProposedAction();
        else
            QListWidget::dragEnterEvent(e);
    }
    void dragMoveEvent(QDragMoveEvent* e) override
    {
        if (e->mimeData()->hasUrls())
            e->acceptProposedAction();
        else
            QListWidget::dragMoveEvent(e);
    }
    void dropEvent(QDropEvent* e) override
    {
        if (e->mimeData()->hasUrls()) {
            QStringList files;
            for (const QUrl& u : e->mimeData()->urls())
                if (u.isLocalFile())
                    files << u.toLocalFile();
            if (onFilesDropped)
                onFilesDropped(files);
            e->acceptProposedAction();
            return;
        }
        QListWidget::dropEvent(e);
    }
};

} // namespace

bool slotAccepts(TemplateSlot::Type type, const MediaItem& item)
{
    if (type == TemplateSlot::Type::Audio)
        return item.info.hasAudio;
    return acceptedTypes(type).contains(item.type);
}

bool slotAcceptsFile(TemplateSlot::Type type, const QString& path)
{
    return acceptedTypes(type).contains(mediaTypeFromExtension(QFileInfo(path).suffix()));
}

TemplateWizard::TemplateWizard(const QVector<TemplateDef>& templates, const Project* project, ThumbnailCache* thumbs,
                               QWidget* parent)
    : QDialog(parent), m_templates(templates), m_project(project), m_thumbs(thumbs)
{
    setWindowTitle(tr("Create Video from Template"));
    QSize size(1040, 720);
    if (const QScreen* screen = parent ? parent->screen() : QGuiApplication::primaryScreen())
        size = size.boundedTo(screen->availableGeometry().size() * 0.9); // small / scaled laptop screens
    resize(size);

    // ---- left: gallery
    m_list = new QListWidget(this);
    m_list->setMinimumWidth(240);
    m_list->setStyleSheet(QStringLiteral(
        "QListWidget { background:#1a1b1e; color:#d6d8dc; border:1px solid #2a2c30; border-radius:6px; }"
        "QListWidget::item { padding:10px 8px; border-bottom:1px solid #232428; }"
        "QListWidget::item:selected { background:#2a3f63; }"));
    for (const TemplateDef& t : m_templates) {
        auto* item = new QListWidgetItem(QStringLiteral("%1\n%2  ·  %3×%4").arg(t.name, t.category)
                                             .arg(t.canvas.width()).arg(t.canvas.height()), m_list);
        item->setData(Qt::UserRole, t.id);
        item->setToolTip(t.sourcePath.startsWith(QLatin1Char(':')) ? tr("Built-in template")
                                                                    : QDir::toNativeSeparators(t.sourcePath));
    }
    m_list->setIconSize(QSize(112, 63));
    startThumbnails();

    // ---- right: description, inputs, options
    m_title = new QLabel(this);
    m_title->setStyleSheet(QStringLiteral("font-size:18px; font-weight:600; color:#e8e9ec;"));
    m_description = new QLabel(this);
    m_description->setWordWrap(true);
    m_description->setStyleSheet(QStringLiteral("color:#a3a6ad;"));

    m_formHost = new QWidget(this);
    m_form = new QFormLayout(m_formHost);
    m_form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(m_formHost);

    auto* inputsBox = new QGroupBox(tr("Your content"), this);
    auto* inputsLayout = new QVBoxLayout(inputsBox);
    inputsLayout->addWidget(scroll);

    auto* optionsBox = new QGroupBox(tr("Options"), this);
    auto* options = new QFormLayout(optionsBox);
    m_destination = new QComboBox(this);
    m_destination->addItem(tr("New project"));
    if (m_project)
        m_destination->addItem(tr("Current project (replaces its timeline — undo with Ctrl+Z)"));
    m_name = new QLineEdit(this);
    m_canvas = new QComboBox(this);
    m_beatSync = new QCheckBox(tr("Cut scenes and entrances on the music's beats"), this);
    m_beatSync->setChecked(true);
    m_bestMoments = new QCheckBox(tr("Use the best moments of each video (sharp, well lit, steady)"), this);
    m_bestMoments->setChecked(true);
    m_smartOrder = new QCheckBox(tr("Smart order: best shot first, similar shots together, skip duplicates and bad clips"), this);
    m_smartOrder->setToolTip(tr("Uses the AI model CLIP when it is set up (Tools → AI Model Manager); "
                                "without it, clips are ordered by picture quality."));
    m_story = new QCheckBox(tr("Story order: opening shot, people, action, reactions, details, ending"), this);
    m_story->setToolTip(tr("Arranges the clips like a story and gives the important shots more time. "
                           "Uses the AI model CLIP (Tools → AI Model Manager); you can change the order before the video is made."));
    m_people = new QCheckBox(tr("Prefer shots with people and smiles"), this);
    m_people->setToolTip(tr("Picks the moments with faces (bigger and smiling ones first) and keeps faces in view when a "
                            "picture is cropped. Uses the face model (Tools → AI Model Manager)."));
    m_lookFor = new QComboBox(this);
    m_lookFor->setEditable(true);
    m_lookFor->addItem(QString());
    for (const char* w : {"people smiling", "people celebrating, cheering", "a person holding a product",
                          "a product close-up", "food being prepared, close-up", "a model walking on a runway",
                          "a football player scoring or celebrating a goal", "a beautiful landscape", "dancing people"})
        m_lookFor->addItem(QString::fromLatin1(w));
    m_lookFor->lineEdit()->setPlaceholderText(tr("Optional: what should the clips show? e.g. people smiling"));
    m_lookFor->setToolTip(tr("Picks the moments (and, with Smart order, the clips) that show this. Uses the AI model CLIP "
                             "(Tools → AI Model Manager). Separate several wishes with commas."));
    m_sceneLength = new QDoubleSpinBox(this);
    m_sceneLength->setRange(0, 30);
    m_sceneLength->setDecimals(1);
    m_sceneLength->setSingleStep(0.5);
    m_sceneLength->setSuffix(tr(" s"));
    m_sceneLength->setSpecialValueText(tr("Template default"));
    m_look = new QComboBox(this);
    options->addRow(tr("Create in"), m_destination);
    options->addRow(tr("Project name"), m_name);
    options->addRow(tr("Canvas"), m_canvas);
    options->addRow(tr("Music"), m_beatSync);
    options->addRow(tr("Clips"), m_bestMoments);
    options->addRow(QString(), m_smartOrder);
    options->addRow(QString(), m_story);
    options->addRow(QString(), m_people);
    options->addRow(tr("Look for"), m_lookFor);
    options->addRow(tr("Scene length"), m_sceneLength);
    options->addRow(tr("Colour look"), m_look);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    m_status->setStyleSheet(QStringLiteral("color:#e0a040;"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    m_create = buttons->addButton(tr("Create Video"), QDialogButtonBox::AcceptRole);
    m_create->setProperty("primary", true);

    auto* right = new QWidget(this);
    auto* rl = new QVBoxLayout(right);
    rl->setContentsMargins(8, 0, 0, 0);
    rl->addWidget(m_title);
    rl->addWidget(m_description);
    rl->addWidget(inputsBox, 1);
    rl->addWidget(optionsBox);
    rl->addWidget(m_status);
    rl->addWidget(buttons);

    auto* split = new QSplitter(this);
    split->addWidget(m_list);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({260, 780});
    auto* outer = new QVBoxLayout(this);
    outer->addWidget(split);

    connect(m_list, &QListWidget::currentRowChanged, this, &TemplateWizard::onTemplateChanged);
    connect(m_destination, &QComboBox::currentIndexChanged, this, [this] {
        const bool fresh = m_destination->currentIndex() == 0;
        m_name->setEnabled(fresh);
        m_canvas->setEnabled(fresh);
        if (!fresh && m_project)
            m_canvas->setToolTip(tr("The current project's canvas is used."));
        onTemplateChanged();
    });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Default destination: the open project when its timeline is empty,
    // otherwise a new project (nothing is replaced unless the user asks).
    if (m_project && m_project->timeline()->duration() == 0)
        m_destination->setCurrentIndex(1);
    if (!m_templates.isEmpty())
        m_list->setCurrentRow(0);
}

const TemplateDef* TemplateWizard::current() const
{
    const int row = m_list->currentRow();
    return row >= 0 && row < m_templates.size() ? &m_templates[row] : nullptr;
}

bool TemplateWizard::hasRepeatSection() const
{
    const TemplateDef* t = current();
    if (!t)
        return false;
    for (const QJsonValue& v : t->json.value(QStringLiteral("sections")).toArray())
        if (!v.toObject().value(QStringLiteral("repeat")).toString().isEmpty())
            return true;
    return false;
}

bool TemplateWizard::selectTemplate(const QString& id)
{
    for (int i = 0; i < m_templates.size(); ++i)
        if (m_templates[i].id == id) {
            m_list->setCurrentRow(i);
            return true;
        }
    return false;
}

void TemplateWizard::onTemplateChanged()
{
    const TemplateDef* t = current();
    if (!t)
        return;
    m_title->setText(t->name);
    m_description->setText(t->description);
    const bool fresh = m_destination->currentIndex() == 0;

    // Project name follows the template until the user types their own.
    if (!m_name->isModified())
        m_name->setText(t->name);

    // Canvas: template size first, then the usual presets.
    m_canvas->blockSignals(true);
    const QSize previous = m_canvas->currentData().toSize();
    m_canvas->clear();
    if (!fresh && m_project) {
        m_canvas->addItem(tr("Project canvas — %1×%2").arg(m_project->settings().width).arg(m_project->settings().height),
                          QSize(m_project->settings().width, m_project->settings().height));
    } else {
        m_canvas->addItem(tr("Template size — %1×%2").arg(t->canvas.width()).arg(t->canvas.height()), t->canvas);
        for (const NewProjectDialog::Preset& p : NewProjectDialog::presets())
            if (QSize(p.width, p.height) != t->canvas)
                m_canvas->addItem(p.label, QSize(p.width, p.height));
        // Keep a size the user picked deliberately (not just the previous template's own size).
        if (previous.isValid() && m_canvas->property("userPicked").toBool()) {
            const int i = m_canvas->findData(previous);
            if (i >= 0)
                m_canvas->setCurrentIndex(i);
        }
    }
    m_canvas->blockSignals(false);
    if (!m_canvas->property("connected").toBool()) {
        m_canvas->setProperty("connected", true);
        connect(m_canvas, &QComboBox::activated, this, [this] { m_canvas->setProperty("userPicked", true); });
    }

    // Colour looks.
    const QString look = m_look->currentData().toString();
    m_look->clear();
    QString gradeName = tr("none");
    for (const ColourLook& l : colourLooks())
        if (l.id == t->grade)
            gradeName = l.name;
    m_look->addItem(tr("Template default (%1)").arg(gradeName), QString());
    for (const ColourLook& l : colourLooks())
        m_look->addItem(l.name, l.id);
    m_look->setCurrentIndex(std::max(0, m_look->findData(look)));

    m_sceneLength->setEnabled(hasRepeatSection());
    m_sceneLength->setToolTip(hasRepeatSection()
                                  ? tr("Length of each photo / clip scene. With music and beat sync it is rounded to whole beats.")
                                  : tr("This template has a fixed length."));
    buildForm();
}

void TemplateWizard::buildForm()
{
    while (m_form->rowCount() > 0)
        m_form->removeRow(0);
    m_refreshers.clear();
    const TemplateDef* t = current();
    if (!t)
        return;
    bool hasAudio = false;
    for (const TemplateSlot& s : t->inputs) {
        QWidget* w = nullptr;
        switch (s.type) {
        case TemplateSlot::Type::Text: {
            auto* e = new QLineEdit(m_formHost);
            e->setPlaceholderText(s.hint.isEmpty() ? s.defaultValue : s.hint);
            e->setText(m_values.value(s.id, s.defaultValue).toString());
            connect(e, &QLineEdit::textEdited, this, [this, id = s.id](const QString& v) {
                m_values[id] = v;
                validate();
            });
            m_refreshers[s.id] = [this, e, s] { e->setText(m_values.value(s.id, s.defaultValue).toString()); };
            w = e;
            break;
        }
        case TemplateSlot::Type::TextList: {
            auto* e = new QPlainTextEdit(m_formHost);
            e->setPlaceholderText(s.hint.isEmpty() ? tr("One per line, in the same order as the media (leave a line empty to skip)")
                                                   : s.hint);
            e->setPlainText(m_values.value(s.id, s.defaultValue).toString());
            e->setFixedHeight(84);
            connect(e, &QPlainTextEdit::textChanged, this, [this, e, id = s.id] {
                m_values[id] = e->toPlainText();
                validate();
            });
            m_refreshers[s.id] = [this, e, s] {
                const QString v = m_values.value(s.id, s.defaultValue).toString();
                if (e->toPlainText() != v)
                    e->setPlainText(v);
            };
            w = e;
            break;
        }
        case TemplateSlot::Type::Colour:
            w = makeColourButton(s);
            break;
        case TemplateSlot::Type::Image:
        case TemplateSlot::Type::Media:
        case TemplateSlot::Type::Audio:
            hasAudio = hasAudio || s.type == TemplateSlot::Type::Audio;
            w = makeFileRow(s);
            break;
        case TemplateSlot::Type::MediaList:
            w = makeListEditor(s);
            break;
        }
        QString label = s.label.isEmpty() ? s.id : s.label;
        if (s.required)
            label += QStringLiteral(" *");
        if (!s.hint.isEmpty())
            w->setToolTip(s.hint);
        m_form->addRow(label, w);
    }
    m_beatSync->setEnabled(hasAudio);
    validate();
}

QWidget* TemplateWizard::makeColourButton(const TemplateSlot& s)
{
    auto* b = new QPushButton(m_formHost);
    b->setMinimumHeight(28);
    auto refresh = [this, b, s] {
        const QVariant v = m_values.value(s.id);
        const QColor c = v.isValid() ? QColor::fromRgba(v.toUInt()) : QColor(s.defaultValue);
        b->setText(c.name(QColor::HexRgb).toUpper());
        b->setStyleSheet(QStringLiteral("QPushButton { background:%1; color:%2; border:1px solid #3a3c42; border-radius:4px; }")
                             .arg(c.name(QColor::HexArgb), c.lightnessF() > 0.55 ? QStringLiteral("#111") : QStringLiteral("#fff")));
    };
    refresh();
    m_refreshers[s.id] = refresh;
    connect(b, &QPushButton::clicked, this, [this, s, refresh] {
        const QVariant v = m_values.value(s.id);
        const QColor start = v.isValid() ? QColor::fromRgba(v.toUInt()) : QColor(s.defaultValue);
        const QColor c = QColorDialog::getColor(start, this, s.label, QColorDialog::ShowAlphaChannel);
        if (c.isValid()) {
            m_values[s.id] = c.rgba();
            refresh();
        }
    });
    return b;
}

QWidget* TemplateWizard::makeFileRow(const TemplateSlot& s)
{
    auto* row = new QWidget(m_formHost);
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 0, 0, 0);
    auto* label = new QLabel(row);
    label->setMinimumWidth(120);
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* choose = new QToolButton(row);
    choose->setText(tr("Choose File…"));
    auto* library = new QToolButton(row);
    library->setText(tr("From Library…"));
    library->setEnabled(m_project != nullptr);
    auto* clear = new QToolButton(row);
    clear->setText(QStringLiteral("✕"));
    clear->setToolTip(tr("Clear"));
    h->addWidget(label, 1);
    h->addWidget(choose);
    h->addWidget(library);
    h->addWidget(clear);

    auto refresh = [this, label, clear, s] {
        const QString path = m_values.value(s.id).toString();
        clear->setEnabled(!path.isEmpty());
        if (path.isEmpty()) {
            label->setText(s.type == TemplateSlot::Type::Audio ? tr("<i>No music — scenes use the chosen length</i>")
                                                               : tr("<i>None</i>"));
            label->setToolTip({});
        } else {
            label->setText(QFileInfo(path).fileName());
            label->setToolTip(QDir::toNativeSeparators(path));
        }
    };
    refresh();
    m_refreshers[s.id] = refresh;
    auto set = [this, refresh, id = s.id](const QStringList& files) {
        if (files.isEmpty())
            return;
        m_values[id] = files.first();
        refresh();
        validate();
    };
    connect(choose, &QToolButton::clicked, this, [this, set, s] { set(pickFiles(s.type, false)); });
    connect(library, &QToolButton::clicked, this, [this, set, s] { set(pickFromLibrary(s.type, false)); });
    connect(clear, &QToolButton::clicked, this, [this, refresh, id = s.id] {
        m_values.remove(id);
        refresh();
        validate();
    });
    return row;
}

QWidget* TemplateWizard::makeListEditor(const TemplateSlot& s)
{
    auto* box = new QWidget(m_formHost);
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    auto* list = new FileList(box);
    list->setMinimumHeight(150);
    auto* hint = new QLabel(tr("Drag to reorder · drop files from Explorer"), box);
    hint->setStyleSheet(QStringLiteral("color:#7c7f86;"));
    auto* buttons = new QHBoxLayout;
    auto* add = new QToolButton(box);
    add->setText(tr("Add Files…"));
    auto* library = new QToolButton(box);
    library->setText(tr("From Library…"));
    library->setEnabled(m_project != nullptr);
    auto* up = new QToolButton(box);
    up->setText(QStringLiteral("▲"));
    up->setToolTip(tr("Move up"));
    auto* down = new QToolButton(box);
    down->setText(QStringLiteral("▼"));
    down->setToolTip(tr("Move down"));
    auto* remove = new QToolButton(box);
    remove->setText(tr("Remove"));
    auto* count = new QLabel(box);
    buttons->addWidget(add);
    buttons->addWidget(library);
    buttons->addStretch(1);
    buttons->addWidget(count);
    buttons->addWidget(up);
    buttons->addWidget(down);
    buttons->addWidget(remove);
    v->addWidget(list);
    v->addLayout(buttons);
    v->addWidget(hint);

    // The list widget is the source of truth while editing; m_values mirrors it.
    auto store = [this, list, count, s] {
        QStringList paths;
        for (int i = 0; i < list->count(); ++i)
            paths << list->item(i)->data(kPathRole).toString();
        m_values[s.id] = paths;
        count->setText(tr("%n item(s)", nullptr, int(paths.size())));
        validate();
    };
    auto append = [this, list, store, s](const QStringList& files) {
        for (const QString& f : files) {
            if (!slotAcceptsFile(s.type, f))
                continue;
            auto* item = new QListWidgetItem(QFileInfo(f).fileName(), list);
            item->setData(kPathRole, f);
            item->setToolTip(QDir::toNativeSeparators(f));
            if (m_project && m_thumbs)
                if (const MediaItem* m = m_project->findMediaByPath(f)) {
                    const QImage img = m_thumbs->cached(*m);
                    if (!img.isNull())
                        item->setIcon(QIcon(QPixmap::fromImage(img.scaledToHeight(36, Qt::SmoothTransformation))));
                }
        }
        store();
    };
    list->onFilesDropped = [append](const QStringList& files) { append(MediaImporter::expandPaths(files)); };
    append(m_values.value(s.id).toStringList());
    m_refreshers[s.id] = [list, append, this, s] {
        list->clear();
        append(m_values.value(s.id).toStringList());
    };
    connect(list->model(), &QAbstractItemModel::rowsMoved, this, store);
    connect(add, &QToolButton::clicked, this, [this, append, s] { append(pickFiles(s.type, true)); });
    connect(library, &QToolButton::clicked, this, [this, append, s] { append(pickFromLibrary(s.type, true)); });
    connect(remove, &QToolButton::clicked, this, [list, store] {
        qDeleteAll(list->selectedItems());
        store();
    });
    auto move = [list, store](int delta) {
        const int row = list->currentRow();
        const int to = row + delta;
        if (row < 0 || to < 0 || to >= list->count())
            return;
        QListWidgetItem* item = list->takeItem(row);
        list->insertItem(to, item);
        list->setCurrentRow(to);
        store();
    };
    connect(up, &QToolButton::clicked, this, [move] { move(-1); });
    connect(down, &QToolButton::clicked, this, [move] { move(+1); });
    return box;
}

QStringList TemplateWizard::pickFiles(TemplateSlot::Type type, bool multiple)
{
    const QString filter = fileFilter(type);
    if (multiple)
        return QFileDialog::getOpenFileNames(this, tr("Choose Photos / Videos"), QString(), filter);
    const QString f = QFileDialog::getOpenFileName(this, tr("Choose a File"), QString(), filter);
    return f.isEmpty() ? QStringList{} : QStringList{f};
}

QStringList TemplateWizard::pickFromLibrary(TemplateSlot::Type type, bool multiple)
{
    if (!m_project)
        return {};
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Choose from Media Library"));
    dlg.resize(460, 520);
    auto* list = new QListWidget(&dlg);
    list->setSelectionMode(multiple ? QAbstractItemView::ExtendedSelection : QAbstractItemView::SingleSelection);
    list->setIconSize(QSize(64, 36));
    for (const MediaItem& m : m_project->media()) {
        if (m.missing || !slotAccepts(type, m))
            continue;
        auto* item = new QListWidgetItem(QStringLiteral("%1\n%2").arg(m.displayName(), mediaTypeName(m.type)), list);
        item->setData(kPathRole, m.path);
        if (m_thumbs) {
            const QImage img = m_thumbs->cached(m);
            if (!img.isNull())
                item->setIcon(QIcon(QPixmap::fromImage(img.scaled(64, 36, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
        }
    }
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    auto* l = new QVBoxLayout(&dlg);
    if (list->count() == 0)
        l->addWidget(new QLabel(tr("The library has no suitable media for this input."), &dlg));
    l->addWidget(list);
    l->addWidget(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    connect(list, &QListWidget::itemDoubleClicked, &dlg, &QDialog::accept);
    if (dlg.exec() != QDialog::Accepted)
        return {};
    QStringList out;
    for (int i = 0; i < list->count(); ++i) // keep library order
        if (list->item(i)->isSelected())
            out << list->item(i)->data(kPathRole).toString();
    return out;
}

QString TemplateWizard::missingInputs() const
{
    const TemplateDef* t = current();
    if (!t)
        return tr("Choose a template.");
    QStringList missing;
    for (const TemplateSlot& s : t->inputs) {
        if (!s.required)
            continue;
        const QString name = s.label.isEmpty() ? s.id : s.label;
        switch (s.type) {
        case TemplateSlot::Type::MediaList: {
            const int need = std::max(1, s.minItems);
            const int have = int(m_values.value(s.id).toStringList().size());
            if (have < need)
                missing << tr("%1 (at least %2)").arg(name).arg(need);
            break;
        }
        case TemplateSlot::Type::Image:
        case TemplateSlot::Type::Media:
        case TemplateSlot::Type::Audio:
            if (m_values.value(s.id).toString().isEmpty())
                missing << name;
            break;
        case TemplateSlot::Type::Colour:
            break;
        default:
            if (m_values.value(s.id, s.defaultValue).toString().trimmed().isEmpty())
                missing << name;
        }
    }
    return missing.isEmpty() ? QString() : tr("Still needed: %1").arg(missing.join(QStringLiteral(", ")));
}

void TemplateWizard::validate()
{
    const QString missing = missingInputs();
    m_status->setText(missing);
    m_create->setEnabled(missing.isEmpty());
}

void TemplateWizard::setText(const QString& slotId, const QString& text)
{
    m_values[slotId] = text;
    if (auto f = m_refreshers.value(slotId))
        f();
    validate();
}

void TemplateWizard::setFiles(const QString& slotId, const QStringList& paths)
{
    const TemplateDef* t = current();
    const TemplateSlot* s = t ? t->slot(slotId) : nullptr;
    if (s && s->type == TemplateSlot::Type::MediaList)
        m_values[slotId] = paths;
    else
        m_values[slotId] = paths.value(0);
    if (auto f = m_refreshers.value(slotId))
        f();
    validate();
}

TemplateRequest TemplateWizard::request() const
{
    TemplateRequest r;
    const TemplateDef* t = current();
    if (!t)
        return r;
    r.tpl = *t;
    for (const TemplateSlot& s : t->inputs) {
        const QVariant v = m_values.value(s.id);
        switch (s.type) {
        case TemplateSlot::Type::Text:
        case TemplateSlot::Type::TextList:
            r.texts[s.id] = v.isValid() ? v.toString() : s.defaultValue;
            break;
        case TemplateSlot::Type::Colour:
            if (v.isValid())
                r.colours[s.id] = v.toUInt();
            break;
        case TemplateSlot::Type::Image:
        case TemplateSlot::Type::Media:
        case TemplateSlot::Type::Audio:
            if (!v.toString().isEmpty())
                r.files[s.id] = v.toString();
            break;
        case TemplateSlot::Type::MediaList:
            r.fileLists[s.id] = v.toStringList();
            break;
        }
    }
    r.beatSync = m_beatSync->isChecked();
    r.bestMoments = m_bestMoments->isChecked();
    r.smartOrder = m_smartOrder->isChecked();
    r.lookFor = m_lookFor->currentText().trimmed();
    r.storyOrder = m_story->isChecked();
    r.preferPeople = m_people->isChecked();
    r.sceneSeconds = m_sceneLength->isEnabled() ? m_sceneLength->value() : 0.0;
    r.look = m_look->currentData().toString();
    r.newProject = m_destination->currentIndex() == 0;
    r.projectName = m_name->text().trimmed().isEmpty() ? t->name : m_name->text().trimmed();
    r.canvas = m_canvas->currentData().toSize();
    if (!r.canvas.isValid())
        r.canvas = t->canvas;
    r.fps = t->fps;
    return r;
}

namespace {
// Neutral sample pictures for the gallery thumbnails (created once).
QStringList sampleMedia(QString* logo)
{
    const QDir dir(QDir(QDir::tempPath()).filePath(QStringLiteral("MotionForgeSamples")));
    QDir().mkpath(dir.path());
    struct Spec { const char* name; QColor a, b; };
    const Spec specs[] = {{"sample_1.png", QColor(0xff, 0x9a, 0x3c), QColor(0x7b, 0x2f, 0x8f)},
                          {"sample_2.png", QColor(0x3a, 0xb7, 0xd6), QColor(0x1d, 0x3b, 0x7a)},
                          {"sample_3.png", QColor(0x7c, 0xd3, 0x6b), QColor(0x14, 0x5c, 0x4a)}};
    QStringList photos;
    for (const Spec& s : specs) {
        const QString path = dir.filePath(QLatin1String(s.name));
        if (!QFileInfo::exists(path)) {
            QImage img(960, 540, QImage::Format_RGB32);
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing);
            QLinearGradient g(0, 0, 0, 540);
            g.setColorAt(0, s.a);
            g.setColorAt(1, s.b);
            p.fillRect(img.rect(), g);
            p.setBrush(QColor(255, 255, 255, 70));
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(640, 200), 110, 110);
            p.setBrush(s.b.darker(160));
            QPolygonF hills;
            hills << QPointF(0, 540) << QPointF(0, 380) << QPointF(260, 300) << QPointF(520, 400) << QPointF(760, 320)
                  << QPointF(960, 390) << QPointF(960, 540);
            p.drawPolygon(hills);
            p.end();
            img.save(path);
        }
        photos << path;
    }
    *logo = dir.filePath(QStringLiteral("sample_logo.png"));
    if (!QFileInfo::exists(*logo)) {
        QImage img(600, 240, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor(0x4d, 0xab, 0xf7));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(10, 20, 200, 200), 46, 46);
        QFont f(QStringLiteral("Segoe UI"));
        f.setPixelSize(120);
        f.setWeight(QFont::Black);
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(QRectF(240, 0, 360, 240), Qt::AlignVCenter, QStringLiteral("LOGO"));
        p.end();
        img.save(*logo);
    }
    return photos;
}
} // namespace

TemplateWizard::~TemplateWizard()
{
    if (m_thumbCancel)
        *m_thumbCancel = true;
    m_thumbWatcher.waitForFinished();
}

void TemplateWizard::startThumbnails()
{
    m_thumbCancel = std::make_shared<std::atomic<bool>>(false);
    auto cancel = m_thumbCancel;
    const QVector<TemplateDef> tpls = m_templates;
    connect(&m_thumbWatcher, &QFutureWatcher<QVector<QImage>>::finished, this, [this] {
        const QVector<QImage> thumbs = m_thumbWatcher.result();
        m_thumbsDone = 0;
        for (int i = 0; i < thumbs.size() && i < m_list->count(); ++i)
            if (!thumbs[i].isNull()) {
                QPixmap pm(112, 63);
                pm.fill(QColor(0x10, 0x11, 0x14));
                QPainter p(&pm);
                const QImage img = thumbs[i].scaled(pm.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                p.drawImage(QPoint((pm.width() - img.width()) / 2, (pm.height() - img.height()) / 2), img);
                p.end();
                m_list->item(i)->setIcon(QIcon(pm));
                ++m_thumbsDone;
            }
    });
    m_thumbWatcher.setFuture(QtConcurrent::run([tpls, cancel]() {
        QVector<QImage> out(tpls.size());
        QString logo;
        const QStringList photos = sampleMedia(&logo);
        for (int i = 0; i < tpls.size() && !*cancel; ++i) {
            const TemplateDef& t = tpls[i];
            Project p;
            ProjectSettings ps;
            ps.width = t.canvas.width();
            ps.height = t.canvas.height();
            p.setSettings(ps);
            GeneratorInput in;
            in.beatSync = false;
            int index = 0;
            auto add = [&](const QString& path) {
                const ImportOutcome o = MediaImporter::importOne(path, nullptr);
                if (!o.error.isEmpty())
                    return QString();
                p.insertMedia(index++, o.item);
                return o.item.id;
            };
            for (const TemplateSlot& s : t.inputs) {
                if (s.type == TemplateSlot::Type::Image)
                    in.media[s.id] = add(logo);
                else if (s.type == TemplateSlot::Type::Media)
                    in.media[s.id] = add(photos.first());
                else if (s.type == TemplateSlot::Type::MediaList)
                    for (const QString& ph : photos)
                        in.lists[s.id] << add(ph);
            }
            const QSize box = t.canvas.scaled(QSize(224, 126), Qt::KeepAspectRatio);
            const QVector<QImage> f = renderTemplatePreview(t, in, p, box, 1, cancel.get());
            if (!f.isEmpty())
                out[i] = f.first();
        }
        return out;
    }));
}

int TemplateWizard::waitForThumbnails(int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (!m_thumbWatcher.isFinished() && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    QCoreApplication::processEvents();
    return m_thumbsDone;
}

} // namespace mf
