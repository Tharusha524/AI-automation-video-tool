#pragma once
// "Save Timeline as Template": name the template and choose which texts and
// colours stay editable (pictures, videos and music are always inputs).

#include "TemplateBuilder.h"

#include <QDialog>

class QLineEdit;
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

} // namespace mf
