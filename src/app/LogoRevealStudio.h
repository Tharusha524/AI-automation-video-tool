#pragma once
// Logo Reveal Studio: choose a logo (+ tagline, colours, music) and see every
// reveal style animate with YOUR logo, then create the chosen one. Styles are
// templates in the "Logo Reveal" category (built-in or user templates), so the
// result is an ordinary editable timeline (via MainWindow::createFromTemplate).

#include "TemplateWizard.h"

#include <QDialog>
#include <QFutureWatcher>
#include <QTimer>

#include <atomic>
#include <memory>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QToolButton;

namespace mf {

class Project;

class LogoRevealStudio : public QDialog {
    Q_OBJECT
public:
    LogoRevealStudio(const QVector<TemplateDef>& templates, const Project* currentProject, const QString& tempDir,
                     QWidget* parent = nullptr);
    ~LogoRevealStudio() override;

    TemplateRequest request() const;

    // For tests / scripting.
    void setLogo(const QString& path);
    void setTagline(const QString& text);
    bool selectStyle(const QString& templateId);
    int styleCount() const;
    // Waits until previews are rendered; returns the number of styles with frames.
    int waitForPreviews(int timeoutMs);

private:
    struct Style {
        TemplateDef tpl;
        QVector<QImage> frames;
    };
    void schedulePreviews();
    void startPreviews();
    void advanceFrame();
    void updateLogoLabel();
    void validate();
    QString previewLogoPath() const;

    QVector<Style> m_styles;
    const Project* m_current;
    QString m_tempDir;
    QString m_logoPath;
    QString m_musicPath;
    quint32 m_accent = 0;      // 0 = style default
    quint32 m_background = 0;  // 0 = style default

    QToolButton* m_logoButton = nullptr;
    QLabel* m_logoLabel = nullptr;
    QLineEdit* m_tagline = nullptr;
    QToolButton* m_accentButton = nullptr;
    QToolButton* m_bgButton = nullptr;
    QToolButton* m_musicButton = nullptr;
    QLabel* m_musicLabel = nullptr;
    QListWidget* m_grid = nullptr;
    QLabel* m_description = nullptr;
    QComboBox* m_canvas = nullptr;
    QComboBox* m_destination = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_create = nullptr;

    QTimer m_debounce;
    QTimer m_anim;
    int m_frame = 0;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    QFutureWatcher<QVector<QVector<QImage>>> m_watcher;
};

} // namespace mf
