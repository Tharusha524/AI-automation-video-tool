#include "EffectsPanel.h"

#include "Effects.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace mf {

namespace {
class EffectTree : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;

protected:
    QStringList mimeTypes() const override { return {QString::fromLatin1(kEffectMimeType)}; }
    QMimeData* mimeData(const QList<QTreeWidgetItem*>& items) const override
    {
        if (items.isEmpty() || items.first()->data(0, Qt::UserRole).toString().isEmpty())
            return nullptr;
        auto* md = new QMimeData;
        md->setData(QString::fromLatin1(kEffectMimeType), items.first()->data(0, Qt::UserRole).toString().toUtf8());
        return md;
    }
};
} // namespace

EffectsPanel::EffectsPanel(QWidget* parent) : QWidget(parent)
{
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(tr("Search effects and transitions"));
    m_search->setClearButtonEnabled(true);
    m_tree = new EffectTree(this);
    m_tree->setHeaderHidden(true);
    m_tree->setDragEnabled(true);
    m_tree->setDragDropMode(QAbstractItemView::DragOnly);
    m_tree->setRootIsDecorated(true);
    m_description = new QLabel(this);
    m_description->setWordWrap(true);
    m_description->setStyleSheet(QStringLiteral("color:#8b8e95; padding:4px;"));
    m_description->setMinimumHeight(48);
    m_apply = new QPushButton(tr("Apply to Selected Clip"), this);
    m_apply->setProperty("primary", true);

    // Effects grouped by category, then transitions.
    QMap<QString, QTreeWidgetItem*> cats;
    for (const EffectDef& d : effectRegistry()) {
        QTreeWidgetItem*& cat = cats[d.category];
        if (!cat) {
            cat = new QTreeWidgetItem(m_tree, {d.category});
            cat->setFlags(Qt::ItemIsEnabled);
        }
        auto* it = new QTreeWidgetItem(cat, {d.heavy ? d.name + tr("  (slower)") : d.name});
        it->setData(0, Qt::UserRole, QStringLiteral("fx:") + d.id);
        it->setData(0, Qt::UserRole + 1, d.description);
        it->setToolTip(0, d.description);
    }
    auto* trCat = new QTreeWidgetItem(m_tree, {tr("Transitions")});
    trCat->setFlags(Qt::ItemIsEnabled);
    for (const TransitionDef& d : transitionRegistry()) {
        auto* it = new QTreeWidgetItem(trCat, {d.name});
        it->setData(0, Qt::UserRole, QStringLiteral("tr:") + d.id);
        it->setData(0, Qt::UserRole + 1,
                    d.description + tr(" Applied as the clip's In transition (drop near a clip's end for Out)."));
        it->setToolTip(0, d.description);
    }
    m_tree->expandAll();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->addWidget(m_search);
    layout->addWidget(m_tree, 1);
    layout->addWidget(m_description);
    layout->addWidget(m_apply);

    connect(m_search, &QLineEdit::textChanged, this, &EffectsPanel::filter);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, &EffectsPanel::current);
    auto emitApply = [this] {
        QTreeWidgetItem* it = m_tree->currentItem();
        const QString key = it ? it->data(0, Qt::UserRole).toString() : QString();
        if (!key.isEmpty())
            emit applyRequested(key.section(':', 0, 0), key.section(':', 1));
    };
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, emitApply);
    connect(m_apply, &QPushButton::clicked, this, emitApply);
    setApplyEnabled(false);
    current();
}

void EffectsPanel::setApplyEnabled(bool enabled)
{
    m_apply->setEnabled(enabled);
    m_apply->setToolTip(enabled ? QString() : tr("Select a clip in the timeline first"));
}

void EffectsPanel::filter(const QString& text)
{
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem* cat = m_tree->topLevelItem(i);
        int visible = 0;
        for (int j = 0; j < cat->childCount(); ++j) {
            QTreeWidgetItem* it = cat->child(j);
            const bool match = text.isEmpty() || it->text(0).contains(text, Qt::CaseInsensitive) ||
                               it->data(0, Qt::UserRole + 1).toString().contains(text, Qt::CaseInsensitive);
            it->setHidden(!match);
            visible += match;
        }
        cat->setHidden(visible == 0);
    }
}

void EffectsPanel::current()
{
    QTreeWidgetItem* it = m_tree->currentItem();
    const QString desc = it ? it->data(0, Qt::UserRole + 1).toString() : QString();
    m_description->setText(desc.isEmpty() ? tr("Pick an effect or transition. Double-click it or drag it onto a clip.")
                                          : desc);
}

} // namespace mf
