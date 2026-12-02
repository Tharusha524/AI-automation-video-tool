#include "HomePage.h"

#include "AppSettings.h"
#include "ProjectStore.h"

#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QVBoxLayout>

namespace mf {

HomePage::HomePage(AppSettings& settings, QWidget* parent) : QWidget(parent), m_settings(settings)
{
    auto* title = new QLabel(QStringLiteral("MotionForge Studio"), this);
    title->setStyleSheet(QStringLiteral("font-size:28px; font-weight:700; color:#e8e9ec;"));
    auto* subtitle = new QLabel(tr("Offline motion graphics & automated video creation"), this);
    subtitle->setStyleSheet(QStringLiteral("font-size:14px; color:#8b8e95;"));

    auto* newBtn = new QPushButton(tr("New Project"), this);
    newBtn->setProperty("primary", true);
    newBtn->setMinimumHeight(38);
    newBtn->setToolTip(tr("Ctrl+N"));
    auto* openBtn = new QPushButton(tr("Open Project…"), this);
    openBtn->setMinimumHeight(38);
    openBtn->setToolTip(tr("Ctrl+O"));

    auto* autoBtn = new QPushButton(tr("Auto Edit (one click)…"), this);
    autoBtn->setProperty("primary", true);
    autoBtn->setMinimumHeight(38);
    autoBtn->setToolTip(tr("Give your clips and music: MotionForge edits the whole video (Ctrl+Shift+A)"));
    auto* tplBtn = new QPushButton(tr("Create Video from Template…"), this);
    tplBtn->setMinimumHeight(38);
    tplBtn->setToolTip(tr("Logo reveal, product ad, social ad, YouTube intro, slideshow… (Ctrl+Shift+N)"));

    auto* logoBtn = new QPushButton(tr("Logo Reveal Studio…"), this);
    logoBtn->setMinimumHeight(38);
    logoBtn->setToolTip(tr("Animate your logo in 8 styles (Ctrl+Shift+L)"));

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(autoBtn);
    buttons->addWidget(newBtn);
    buttons->addWidget(tplBtn);
    buttons->addWidget(logoBtn);
    buttons->addWidget(openBtn);
    buttons->addStretch(1);

    auto* recentTitle = new QLabel(tr("Recent Projects"), this);
    recentTitle->setStyleSheet(QStringLiteral("font-size:15px; font-weight:600; color:#c3c5ca; margin-top:18px;"));
    m_recent = new QListWidget(this);
    m_recent->setStyleSheet(QStringLiteral(
        "QListWidget { background:#1a1b1e; border:1px solid #2a2c30; border-radius:6px; }"
        "QListWidget::item { padding:10px; border-bottom:1px solid #232428; }"
        "QListWidget::item:selected { background:#2a3f63; }"));
    m_recent->setContextMenuPolicy(Qt::CustomContextMenu);

    auto* column = new QVBoxLayout;
    column->addWidget(title);
    column->addWidget(subtitle);
    column->addSpacing(22);
    column->addLayout(buttons);
    column->addWidget(recentTitle);
    column->addWidget(m_recent, 1);

    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(48, 40, 48, 40);
    outer->addStretch(1);
    outer->addLayout(column, 4);
    outer->addStretch(1);

    connect(newBtn, &QPushButton::clicked, this, &HomePage::newProjectRequested);
    connect(openBtn, &QPushButton::clicked, this, &HomePage::openProjectRequested);
    connect(tplBtn, &QPushButton::clicked, this, &HomePage::templateRequested);
    connect(autoBtn, &QPushButton::clicked, this, &HomePage::autoEditRequested);
    connect(logoBtn, &QPushButton::clicked, this, &HomePage::logoStudioRequested);
    connect(m_recent, &QListWidget::itemActivated, this,
            [this](QListWidgetItem* item) { emit openRecentRequested(item->data(Qt::UserRole).toString()); });
    connect(m_recent, &QListWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        QListWidgetItem* item = m_recent->itemAt(pos);
        if (!item)
            return;
        QMenu menu(this);
        menu.addAction(tr("Remove from List"), this, [this, path = item->data(Qt::UserRole).toString()] {
            m_settings.removeRecentProject(path);
            refresh();
        });
        menu.exec(m_recent->viewport()->mapToGlobal(pos));
    });
    refresh();
}

void HomePage::refresh()
{
    m_recent->clear();
    const QStringList recent = m_settings.recentProjects();
    for (const QString& path : recent) {
        const QFileInfo fi(path);
        QString text;
        bool exists = fi.exists();
        if (exists) {
            const ProjectHeader h = ProjectStore::readHeader(path);
            const QString name = h.ok && !h.name.isEmpty() ? h.name : fi.completeBaseName();
            text = QStringLiteral("%1\n%2  ·  %3 media  ·  saved %4")
                       .arg(name, QDir::toNativeSeparators(path))
                       .arg(h.mediaCount)
                       .arg(QLocale().toString(fi.lastModified(), QLocale::ShortFormat));
        } else {
            text = QStringLiteral("%1\n%2  ·  not found").arg(fi.completeBaseName(), QDir::toNativeSeparators(path));
        }
        auto* item = new QListWidgetItem(text, m_recent);
        item->setData(Qt::UserRole, path);
        if (!exists)
            item->setForeground(QColor(0x6c, 0x6f, 0x76));
    }
    if (recent.isEmpty()) {
        auto* item = new QListWidgetItem(tr("No recent projects. Create one to get started."), m_recent);
        item->setFlags(Qt::NoItemFlags);
    }
}

} // namespace mf
