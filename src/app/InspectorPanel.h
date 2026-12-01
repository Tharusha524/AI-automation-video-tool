#pragma once

#include <QPointer>
#include <QWidget>

class QFormLayout;
class QLabel;
class QGroupBox;

namespace mf {

class Project;

// Shows project settings and the technical details of the selected media.
// (Keyframe/property editing is added in Phase 4.)
class InspectorPanel : public QWidget {
    Q_OBJECT
public:
    explicit InspectorPanel(QWidget* parent = nullptr);

    void setProject(Project* project);
    void showMedia(const QString& mediaId);

private:
    void refreshProject();
    void refreshMedia();
    static void clearForm(QFormLayout* form);
    static void addRow(QFormLayout* form, const QString& label, const QString& value, const QString& color = {});

    QPointer<Project> m_project;
    QString m_mediaId;
    QFormLayout* m_projectForm;
    QFormLayout* m_mediaForm;
    QGroupBox* m_mediaBox;
    QLabel* m_hint;
};

} // namespace mf
