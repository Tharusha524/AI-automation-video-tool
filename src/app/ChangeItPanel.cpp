#include "ChangeItPanel.h"

#include "EditWishes.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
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
    m_prompt->setPlaceholderText(tr("e.g. make it 30 seconds and the captions yellow (any words, any language)"));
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

    // The look: each choice is said in words, as if typed (one way of working).
    auto say = [this](QPushButton* b, const QString& words) {
        connect(b, &QPushButton::clicked, this, [this, words] { emit promptRequested(words); });
    };
    auto menuButton = [&](const QString& text, const QVector<std::pair<QString, QString>>& items) {
        auto* b = new QPushButton(text, this);
        auto* menu = new QMenu(b);
        for (const auto& [label, words] : items) {
            if (label.isEmpty()) {
                menu->addSeparator();
                continue;
            }
            const QString w = words;
            connect(menu->addAction(label), &QAction::triggered, this, [this, w] { emit promptRequested(w); });
        }
        b->setMenu(menu);
        m_buttons << b;
        return b;
    };
    auto* behind = new QPushButton(tr("Text behind…"), this);
    behind->setToolTip(tr("Big words behind the people (needs the people model)."));
    say(behind, QStringLiteral("text behind me"));
    m_buttons << behind;
    auto* background = menuButton(tr("Background"), {{tr("Blur it"), QStringLiteral("blur the background")},
                                                     {tr("Plain colour"), QStringLiteral("plain background")},
                                                     {tr("Picture or video…"), QStringLiteral("new background")},
                                                     {QString(), QString()},
                                                     {tr("The original"), QStringLiteral("original background")}});
    background->setToolTip(tr("Changes what is behind the people (needs the people model)."));
    auto* logo = new QPushButton(tr("Logo…"), this);
    say(logo, QStringLiteral("add my logo"));
    m_buttons << logo;
    auto* effect = menuButton(tr("Effect"), {{tr("Black and white"), QStringLiteral("black and white")},
                                             {tr("Vintage"), QStringLiteral("vintage look")},
                                             {tr("Warm"), QStringLiteral("warm colours")},
                                             {tr("Cool"), QStringLiteral("cool colours")},
                                             {tr("Brighter"), QStringLiteral("brighter")},
                                             {tr("Glow"), QStringLiteral("glow")},
                                             {tr("Dark edges"), QStringLiteral("dark edges")},
                                             {tr("Film grain"), QStringLiteral("film grain")},
                                             {QString(), QString()},
                                             {tr("No effects"), QStringLiteral("no effects")}});
    auto* particles = menuButton(tr("Particles"), {{tr("Confetti"), QStringLiteral("add confetti")},
                                                   {tr("Snow"), QStringLiteral("add snow")},
                                                   {tr("Sparkles"), QStringLiteral("add sparkles")},
                                                   {tr("Embers"), QStringLiteral("add embers")},
                                                   {tr("Dust"), QStringLiteral("add dust")},
                                                   {tr("Rain"), QStringLiteral("add rain")},
                                                   {tr("Bubbles"), QStringLiteral("add bubbles")},
                                                   {tr("Stars"), QStringLiteral("add stars")},
                                                   {QString(), QString()},
                                                   {tr("None"), QStringLiteral("no particles")}});
    auto* motion = menuButton(tr("Movement"), {{tr("Slow zoom"), QStringLiteral("slow zoom")},
                                               {tr("Camera shake"), QStringLiteral("camera shake")},
                                               {QString(), QString()},
                                               {tr("Still"), QStringLiteral("no movement")}});
    grid->addWidget(new QLabel(QStringLiteral("<b>%1</b>").arg(tr("Look")), this), row, 0, Qt::AlignLeft | Qt::AlignVCenter);
    grid->addWidget(behind, row, 1);
    grid->addWidget(background, row, 2);
    grid->addWidget(logo, row, 3);
    ++row;
    grid->addWidget(effect, row, 1);
    grid->addWidget(particles, row, 2);
    grid->addWidget(motion, row, 3);
    ++row;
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
