#include "ChangeItPanel.h"

#include "EditWishes.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace mf {

ChangeItPanel::ChangeItPanel(QWidget* parent)
    : QWidget(parent)
{
    auto* root = new QVBoxLayout(this);
    auto* intro = new QLabel(tr("Tell me what to change, or click a button. Each change can be undone."), this);
    intro->setWordWrap(true);
    root->addWidget(intro);
    auto* ask = new QHBoxLayout;
    m_prompt = new QLineEdit(this);
    m_prompt->setPlaceholderText(tr("e.g. make it 30 seconds and the captions yellow"));
    m_prompt->setClearButtonEnabled(true);
    m_prompt->setToolTip(tr("For example:\n• %1").arg(wishExamples().join(QStringLiteral("\n• "))));
    m_doIt = new QPushButton(tr("Do it"), this);
    m_doIt->setDefault(true);
    auto send = [this] {
        const QString t = m_prompt->text().trimmed();
        if (!t.isEmpty())
            emit promptRequested(t);
    };
    connect(m_prompt, &QLineEdit::returnPressed, this, send);
    connect(m_doIt, &QPushButton::clicked, this, send);
    ask->addWidget(m_prompt, 1);
    ask->addWidget(m_doIt);
    root->addLayout(ask);
    m_buttons << m_doIt;

    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(6);
    int row = 0;
    auto addRow = [&](const QString& name, const QVector<std::pair<QString, AutoChange>>& items) {
        auto* label = new QLabel(QStringLiteral("<b>%1</b>").arg(name), this);
        grid->addWidget(label, row, 0, Qt::AlignLeft | Qt::AlignVCenter);
        int col = 1;
        for (const auto& [text, change] : items) {
            auto* b = new QPushButton(text, this);
            b->setProperty("autoChange", int(change));
            connect(b, &QPushButton::clicked, this, [this, change] { emit changeRequested(change); });
            grid->addWidget(b, row, col++);
            m_buttons << b;
        }
        ++row;
    };
    addRow(tr("Length"), {{tr("Shorter"), AutoChange::Shorter}, {tr("Longer"), AutoChange::Longer}});
    m_lengthHint = new QLabel(this);
    m_lengthHint->setWordWrap(true);
    m_lengthHint->setStyleSheet(QStringLiteral("color: palette(mid);"));
    grid->addWidget(m_lengthHint, row++, 1, 1, 4);
    addRow(tr("Captions"), {{tr("Bigger"), AutoChange::CaptionsBigger},
                            {tr("Smaller"), AutoChange::CaptionsSmaller},
                            {tr("Higher"), AutoChange::CaptionsHigher},
                            {tr("Lower"), AutoChange::CaptionsLower}});
    addRow(QString(), {{tr("On / Off"), AutoChange::CaptionsOnOff}});
    addRow(tr("Music"), {{tr("Quieter"), AutoChange::MusicQuieter},
                         {tr("Louder"), AutoChange::MusicLouder},
                         {tr("Change…"), AutoChange::MusicChange},
                         {tr("Off"), AutoChange::MusicOff}});
    addRow(tr("Style"), {{tr("Try another style"), AutoChange::OtherStyle}});
    root->addLayout(grid);

    auto* undo = new QPushButton(tr("Undo last change"), this);
    connect(undo, &QPushButton::clicked, this, &ChangeItPanel::undoRequested);
    m_buttons << undo;
    root->addWidget(undo);

    m_result = new QLabel(this);
    m_result->setWordWrap(true);
    m_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
    root->addWidget(m_result);
    root->addStretch(1);
    setTalk(false);
}

void ChangeItPanel::setResult(const QString& text) { m_result->setText(text); }

void ChangeItPanel::setBusy(bool busy)
{
    for (QPushButton* b : m_buttons)
        b->setEnabled(!busy);
    m_prompt->setEnabled(!busy);
    if (!busy && !m_prompt->hasFocus())
        m_prompt->setFocus();
}

void ChangeItPanel::setTalk(bool talk)
{
    m_lengthHint->setText(talk ? tr("Keeps fewer or more sentences, in their order.")
                               : tr("Shorter or longer scenes."));
}

} // namespace mf
