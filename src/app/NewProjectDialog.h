#pragma once

#include "Project.h"

#include <QDialog>

class QComboBox;
class QLineEdit;
class QLabel;
class QPushButton;

namespace mf {

class NewProjectDialog : public QDialog {
    Q_OBJECT
public:
    NewProjectDialog(const QString& defaultFolder, QWidget* parent = nullptr);

    ProjectSettings projectSettings() const;
    QString filePath() const;   // folder/name.mfproj (made unique)

    struct Preset { QString label; int width; int height; };
    static QList<Preset> presets();
    static QList<std::pair<QString, Rational>> frameRates();
    static QString uniqueFilePath(const QString& folder, const QString& name);
    static QString sanitizeFileName(const QString& name);

private:
    void validate();

    QLineEdit* m_name;
    QLineEdit* m_folder;
    QComboBox* m_preset;
    QComboBox* m_fps;
    QLabel* m_target;
    QPushButton* m_ok = nullptr;
};

} // namespace mf
