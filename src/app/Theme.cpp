#include "Theme.h"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>

namespace mf {

void applyDarkTheme(QApplication& app)
{
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    QPalette p;
    const QColor window(0x1e, 0x1f, 0x22);
    const QColor base(0x16, 0x17, 0x19);
    const QColor alt(0x24, 0x25, 0x29);
    const QColor text(0xdc, 0xdd, 0xe0);
    const QColor dim(0x7c, 0x7f, 0x86);
    const QColor button(0x2b, 0x2d, 0x31);
    const QColor accent(0x3d, 0x8b, 0xfd);

    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, alt);
    p.setColor(QPalette::ToolTipBase, alt);
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, dim);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, button);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, Qt::white);
    p.setColor(QPalette::Highlight, accent);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, accent);
    p.setColor(QPalette::Mid, QColor(0x3a, 0x3c, 0x41));
    p.setColor(QPalette::Dark, QColor(0x12, 0x13, 0x15));
    p.setColor(QPalette::Light, QColor(0x45, 0x47, 0x4d));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, dim);
    p.setColor(QPalette::Disabled, QPalette::Highlight, QColor(0x3a, 0x3c, 0x41));
    app.setPalette(p);

    app.setStyleSheet(QStringLiteral(R"(
        QMainWindow::separator { background: #121315; width: 4px; height: 4px; }
        QDockWidget { titlebar-close-icon: none; }
        QDockWidget::title {
            background: #25262a; padding: 5px 8px; border-bottom: 1px solid #121315;
            font-weight: 600; color: #b9bbc0;
        }
        QToolBar { background: #232428; border: none; spacing: 4px; padding: 3px; }
        QStatusBar { background: #18191b; color: #9a9da4; }
        QMenuBar { background: #1b1c1f; }
        QMenuBar::item:selected { background: #2f3136; }
        QMenu { background: #24262a; border: 1px solid #34363b; }
        QMenu::item { padding: 5px 24px 5px 20px; }
        QMenu::item:selected { background: #3d8bfd; color: white; }
        QMenu::separator { height: 1px; background: #34363b; margin: 4px 8px; }
        QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
            background: #141517; border: 1px solid #34363b; border-radius: 4px; padding: 4px 6px;
            selection-background-color: #3d8bfd;
        }
        QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: #3d8bfd; }
        QPushButton {
            background: #2e3035; border: 1px solid #3a3c42; border-radius: 4px; padding: 6px 14px;
        }
        QPushButton:hover { background: #363940; }
        QPushButton:pressed { background: #26282c; }
        QPushButton[primary="true"] { background: #3d8bfd; border-color: #3d8bfd; color: white; font-weight: 600; }
        QPushButton[primary="true"]:hover { background: #5599ff; }
        QTabWidget::pane { border: 1px solid #2c2e33; top: -1px; }
        QTabBar::tab { background: #222327; padding: 6px 14px; border: 1px solid #2c2e33; border-bottom: none; }
        QTabBar::tab:selected { background: #2c2e33; color: white; }
        QGroupBox { border: 1px solid #2f3136; border-radius: 6px; margin-top: 14px; padding-top: 8px; }
        QGroupBox::title { subcontrol-origin: margin; left: 10px; padding: 0 4px; color: #9a9da4; }
        QListView, QListWidget, QTreeView { border: none; }
        QScrollBar:vertical { background: #1a1b1e; width: 10px; }
        QScrollBar::handle:vertical { background: #3a3c42; border-radius: 4px; min-height: 30px; }
        QScrollBar:horizontal { background: #1a1b1e; height: 10px; }
        QScrollBar::handle:horizontal { background: #3a3c42; border-radius: 4px; min-width: 30px; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QProgressBar { background: #141517; border: 1px solid #34363b; border-radius: 3px; text-align: center; height: 14px; }
        QProgressBar::chunk { background: #3d8bfd; border-radius: 2px; }
        QToolTip { background: #24262a; color: #dcdde0; border: 1px solid #3a3c42; padding: 4px; }
    )"));
}

} // namespace mf
