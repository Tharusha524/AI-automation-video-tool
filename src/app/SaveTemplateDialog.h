#pragma once
// "Save Timeline as Template": name the template and choose which texts and
// colours stay editable (pictures, videos and music are always inputs).

#include "TemplateBuilder.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QTableWidget;

namespace mf {

class SaveTemplateDialog : public QDialog {
    Q_OBJECT
public:
    SaveTemplateDialog(const QVector<TemplateInputChoice>& inputs, const QString& suggestedName,
                       QWidget* parent = nullptr);
    TemplateBuildSpec spec() const;

    // For tests: fill the form without clicking.
    void setName(const QString& name);
    void setEditable(int row, bool editable);
    void setLabel(int row, const QString& label);

private:
    QVector<TemplateInputChoice> m_inputs;
    QLineEdit* m_name;
    QLineEdit* m_category;
    QPlainTextEdit* m_description;
    QTableWidget* m_table;
};

// File -> Manage My Templates: edit the details of saved templates, delete
// them, or make an editable copy of any template.
class TemplateManagerDialog : public QDialog {
    Q_OBJECT
public:
    TemplateManagerDialog(const QString& userDir, QWidget* parent = nullptr);
    // For tests: the templates listed and the selected one.
    int count() const;
    void select(int row);
    void setDetails(const QString& name, const QString& category, const QString& description);
    void setSlotLabel(int row, const QString& label, const QString& defaultValue, bool required);
    bool saveCurrent(QString* error = nullptr);
    bool deleteCurrent(bool confirm);
    QString copyCurrent(QString* error = nullptr);

private:
    void reload(const QString& selectPath = {});
    void showCurrent();
    QString m_dir;
    QVector<TemplateDef> m_templates;
    QListWidget* m_list = nullptr;
    QLineEdit* m_name = nullptr;
    QLineEdit* m_category = nullptr;
    QPlainTextEdit* m_description = nullptr;
    QTableWidget* m_slots = nullptr;
    QLabel* m_note = nullptr;
};

} // namespace mf
