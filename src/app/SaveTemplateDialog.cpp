#include "SaveTemplateDialog.h"

#include <QDialogButtonBox>
#include <QSignalBlocker>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QListWidget>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace mf {

namespace {
QString kindName(TemplateInputChoice::Kind k)
{
    switch (k) {
    case TemplateInputChoice::Kind::Text: return QObject::tr("Text");
    case TemplateInputChoice::Kind::Picture: return QObject::tr("Picture");
    case TemplateInputChoice::Kind::Video: return QObject::tr("Video");
    case TemplateInputChoice::Kind::Colour: return QObject::tr("Colour");
    case TemplateInputChoice::Kind::Music: return QObject::tr("Music");
    }
    return {};
}

bool alwaysInput(TemplateInputChoice::Kind k)
{
    return k == TemplateInputChoice::Kind::Picture || k == TemplateInputChoice::Kind::Video ||
           k == TemplateInputChoice::Kind::Music;
}
} // namespace

SaveTemplateDialog::SaveTemplateDialog(const QVector<TemplateInputChoice>& inputs, const QString& suggestedName,
                                       QWidget* parent)
    : QDialog(parent), m_inputs(inputs)
{
    setWindowTitle(tr("Save Timeline as Template"));
    resize(720, 560);
    auto* v = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Your timeline becomes a template in the Template Wizard. Every layer, animation and "
                                "effect is kept. Tick what people should fill in next time; pictures, videos and "
                                "music are always replaced."),
                             this);
    intro->setWordWrap(true);
    v->addWidget(intro);

    auto* form = new QFormLayout;
    m_name = new QLineEdit(suggestedName, this);
    m_category = new QLineEdit(QStringLiteral("My Templates"), this);
    m_description = new QPlainTextEdit(this);
    m_description->setPlaceholderText(tr("What is this template for? (shown in the wizard)"));
    m_description->setFixedHeight(56);
    form->addRow(tr("Name"), m_name);
    form->addRow(tr("Category"), m_category);
    form->addRow(tr("Description"), m_description);
    v->addLayout(form);

    m_table = new QTableWidget(int(inputs.size()), 3, this);
    m_table->setHorizontalHeaderLabels({tr("Input"), tr("Label in the wizard"), tr("Now")});
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    for (int r = 0; r < inputs.size(); ++r) {
        const TemplateInputChoice& in = inputs[r];
        auto* kind = new QTableWidgetItem(in.uses > 1 ? tr("%1 (%2 layers)").arg(kindName(in.kind)).arg(in.uses)
                                                       : kindName(in.kind));
        kind->setFlags(Qt::ItemIsEnabled | (alwaysInput(in.kind) ? Qt::NoItemFlags : Qt::ItemIsUserCheckable));
        kind->setCheckState(in.editable || alwaysInput(in.kind) ? Qt::Checked : Qt::Unchecked);
        if (alwaysInput(in.kind))
            kind->setToolTip(tr("A template doesn't carry files: this is always asked for."));
        m_table->setItem(r, 0, kind);
        m_table->setItem(r, 1, new QTableWidgetItem(in.label));
        auto* now = new QTableWidgetItem(in.current.simplified());
        now->setFlags(Qt::ItemIsEnabled);
        if (in.kind == TemplateInputChoice::Kind::Colour) {
            QPixmap sw(14, 14);
            sw.fill(QColor::fromRgba(colorFromString(in.current, 0)));
            now->setIcon(sw);
        }
        m_table->setItem(r, 2, now);
    }
    v->addWidget(m_table, 1);
    if (inputs.isEmpty())
        v->addWidget(new QLabel(tr("Nothing to fill in: the template will always look exactly like this."), this));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto updateOk = [this, buttons] {
        buttons->button(QDialogButtonBox::Save)->setEnabled(!m_name->text().trimmed().isEmpty());
    };
    connect(m_name, &QLineEdit::textChanged, this, updateOk);
    updateOk();
    v->addWidget(buttons);
}

TemplateBuildSpec SaveTemplateDialog::spec() const
{
    TemplateBuildSpec s;
    s.name = m_name->text().trimmed();
    s.category = m_category->text().trimmed();
    s.description = m_description->toPlainText().trimmed();
    s.inputs = m_inputs;
    for (int r = 0; r < s.inputs.size(); ++r) {
        TemplateInputChoice& in = s.inputs[r];
        in.editable = alwaysInput(in.kind) || m_table->item(r, 0)->checkState() == Qt::Checked;
        const QString label = m_table->item(r, 1)->text().trimmed();
        if (!label.isEmpty())
            in.label = label;
    }
    return s;
}

void SaveTemplateDialog::setName(const QString& name) { m_name->setText(name); }

void SaveTemplateDialog::setEditable(int row, bool editable)
{
    if (auto* it = m_table->item(row, 0))
        it->setCheckState(editable ? Qt::Checked : Qt::Unchecked);
}

void SaveTemplateDialog::setLabel(int row, const QString& label)
{
    if (auto* it = m_table->item(row, 1))
        it->setText(label);
}

// ================================================================ manager
TemplateManagerDialog::TemplateManagerDialog(const QString& userDir, QWidget* parent) : QDialog(parent), m_dir(userDir)
{
    setWindowTitle(tr("Manage My Templates"));
    resize(860, 560);
    m_list = new QListWidget(this);
    m_list->setMinimumWidth(240);
    m_name = new QLineEdit(this);
    m_category = new QLineEdit(this);
    m_description = new QPlainTextEdit(this);
    m_description->setFixedHeight(64);
    m_slots = new QTableWidget(0, 4, this);
    m_slots->setHorizontalHeaderLabels({tr("Input"), tr("Label in the wizard"), tr("Default"), tr("Required")});
    m_slots->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_slots->verticalHeader()->hide();
    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    auto* form = new QFormLayout;
    form->addRow(tr("Name"), m_name);
    form->addRow(tr("Category"), m_category);
    form->addRow(tr("Description"), m_description);
    auto* save = new QPushButton(tr("Save Changes"), this);
    auto* copy = new QPushButton(tr("Make an Editable Copy"), this);
    auto* del = new QPushButton(tr("Delete"), this);
    auto* close = new QPushButton(tr("Close"), this);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(save);
    buttons->addWidget(copy);
    buttons->addWidget(del);
    buttons->addStretch(1);
    buttons->addWidget(close);
    auto* right = new QVBoxLayout;
    right->addLayout(form);
    right->addWidget(m_slots, 1);
    right->addWidget(m_note);
    right->addLayout(buttons);
    auto* layout = new QHBoxLayout(this);
    layout->addWidget(m_list);
    layout->addLayout(right, 1);
    connect(m_list, &QListWidget::currentRowChanged, this, [this] { showCurrent(); });
    connect(save, &QPushButton::clicked, this, [this] {
        QString err;
        if (!saveCurrent(&err))
            QMessageBox::warning(this, tr("Manage My Templates"), err);
    });
    connect(copy, &QPushButton::clicked, this, [this] {
        QString err;
        if (copyCurrent(&err).isEmpty())
            QMessageBox::warning(this, tr("Manage My Templates"), err);
    });
    connect(del, &QPushButton::clicked, this, [this] { deleteCurrent(true); });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    reload();
}

void TemplateManagerDialog::reload(const QString& selectPath)
{
    m_templates = loadTemplates(m_dir);
    // Your own first, then the built-in ones (read-only; copy to edit).
    std::stable_sort(m_templates.begin(), m_templates.end(), [](const TemplateDef& a, const TemplateDef& b) {
        return !a.sourcePath.startsWith(QLatin1Char(':')) && b.sourcePath.startsWith(QLatin1Char(':'));
    });
    const QSignalBlocker b(m_list);
    m_list->clear();
    int sel = 0;
    for (int i = 0; i < m_templates.size(); ++i) {
        const TemplateDef& t = m_templates[i];
        const bool builtIn = t.sourcePath.startsWith(QLatin1Char(':'));
        m_list->addItem(builtIn ? tr("%1  (built-in)").arg(t.name) : t.name);
        if (!selectPath.isEmpty() && QFileInfo(t.sourcePath) == QFileInfo(selectPath))
            sel = i;
    }
    m_list->setCurrentRow(m_templates.isEmpty() ? -1 : sel);
    showCurrent();
}

void TemplateManagerDialog::showCurrent()
{
    const int r = m_list->currentRow();
    const bool ok = r >= 0 && r < m_templates.size();
    const TemplateDef t = ok ? m_templates[r] : TemplateDef();
    const bool editable = ok && !t.sourcePath.startsWith(QLatin1Char(':'));
    m_name->setText(t.name);
    m_category->setText(t.category);
    m_description->setPlainText(t.description);
    for (QWidget* w : std::initializer_list<QWidget*>{m_name, m_category, m_description, m_slots})
        w->setEnabled(editable);
    m_slots->setRowCount(int(t.inputs.size()));
    for (int i = 0; i < t.inputs.size(); ++i) {
        const TemplateSlot& s = t.inputs[i];
        auto* id = new QTableWidgetItem(s.id);
        id->setFlags(Qt::ItemIsEnabled);
        m_slots->setItem(i, 0, id);
        m_slots->setItem(i, 1, new QTableWidgetItem(s.label));
        m_slots->setItem(i, 2, new QTableWidgetItem(s.defaultValue));
        auto* req = new QTableWidgetItem;
        req->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        req->setCheckState(s.required ? Qt::Checked : Qt::Unchecked);
        m_slots->setItem(i, 3, req);
    }
    m_note->setText(!ok         ? tr("No templates yet: use File → Save Timeline as Template.")
                    : editable ? tr("Your template: %1").arg(QDir::toNativeSeparators(t.sourcePath))
                               : tr("A built-in template can't be changed: make an editable copy."));
}

int TemplateManagerDialog::count() const { return int(m_templates.size()); }
void TemplateManagerDialog::select(int row) { m_list->setCurrentRow(row); }

void TemplateManagerDialog::setDetails(const QString& name, const QString& category, const QString& description)
{
    m_name->setText(name);
    m_category->setText(category);
    m_description->setPlainText(description);
}

void TemplateManagerDialog::setSlotLabel(int row, const QString& label, const QString& defaultValue, bool required)
{
    if (row < 0 || row >= m_slots->rowCount())
        return;
    m_slots->item(row, 1)->setText(label);
    m_slots->item(row, 2)->setText(defaultValue);
    m_slots->item(row, 3)->setCheckState(required ? Qt::Checked : Qt::Unchecked);
}

bool TemplateManagerDialog::saveCurrent(QString* error)
{
    const int r = m_list->currentRow();
    if (r < 0 || r >= m_templates.size())
        return false;
    QVector<TemplateSlot> slotList = m_templates[r].inputs;
    for (int i = 0; i < slotList.size() && i < m_slots->rowCount(); ++i) {
        slotList[i].label = m_slots->item(i, 1)->text().trimmed();
        slotList[i].defaultValue = m_slots->item(i, 2)->text();
        slotList[i].required = m_slots->item(i, 3)->checkState() == Qt::Checked;
    }
    const QString path = m_templates[r].sourcePath;
    if (!saveTemplateDetails(path, m_name->text(), m_category->text(), m_description->toPlainText(), slotList, error))
        return false;
    reload(path);
    return true;
}

bool TemplateManagerDialog::deleteCurrent(bool confirm)
{
    const int r = m_list->currentRow();
    if (r < 0 || r >= m_templates.size() || m_templates[r].sourcePath.startsWith(QLatin1Char(':')))
        return false;
    if (confirm && QMessageBox::question(this, tr("Delete Template"),
                                         tr("Delete \"%1\"? This can't be undone.").arg(m_templates[r].name)) != QMessageBox::Yes)
        return false;
    const bool ok = QFile::remove(m_templates[r].sourcePath);
    reload();
    return ok;
}

QString TemplateManagerDialog::copyCurrent(QString* error)
{
    const int r = m_list->currentRow();
    if (r < 0 || r >= m_templates.size())
        return {};
    const QString path = copyTemplateToUser(m_templates[r], m_dir, error);
    if (!path.isEmpty())
        reload(path);
    return path;
}

} // namespace mf
