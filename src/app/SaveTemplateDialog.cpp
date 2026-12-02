#include "SaveTemplateDialog.h"

#include <QDialogButtonBox>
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

} // namespace mf
