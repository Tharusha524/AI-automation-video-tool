#pragma once
// In-memory project model. It is the single source of truth while editing;
// ProjectStore serializes it to/from the SQLite project file.

#include "MediaItem.h"
#include "Flicks.h"
#include "Timeline.h"
#include "UndoStack.h"

#include <QByteArray>
#include <QDateTime>
#include <QObject>

#include <memory>
#include <QVector>

namespace mf {

struct ProjectSettings {
    QString name = QStringLiteral("Untitled");
    int width = 1920;
    int height = 1080;
    Rational frameRate{30, 1};
    int sampleRate = 48000;

    friend bool operator==(const ProjectSettings&, const ProjectSettings&) = default;
};

class Project : public QObject {
    Q_OBJECT
public:
    explicit Project(QObject* parent = nullptr);
    ~Project() override;

    QString id() const { return m_id; }
    void setId(const QString& id) { m_id = id; }

    const ProjectSettings& settings() const { return m_settings; }
    void setSettings(const ProjectSettings& s);

    QString filePath() const { return m_filePath; }
    void setFilePath(const QString& path);

    QDateTime created() const { return m_created; }
    void setCreated(const QDateTime& dt) { m_created = dt; }

    // --- media pool -------------------------------------------------------
    const QVector<MediaItem>& media() const { return m_media; }
    int mediaCount() const { return int(m_media.size()); }
    int indexOfMedia(const QString& id) const;
    const MediaItem* findMedia(const QString& id) const;
    const MediaItem* findMediaByPath(const QString& path) const;
    int missingMediaCount() const;

    void insertMedia(int index, const MediaItem& item);
    MediaItem takeMedia(int index);
    void updateMedia(const MediaItem& item); // matched by id

    // --- workspace (dock layout saved with the project) --------------------
    QByteArray workspaceState() const { return m_workspaceState; }
    void setWorkspaceState(const QByteArray& state) { m_workspaceState = state; }

    // A detached copy of everything that is saved (id, settings, media,
    // timeline, layout). Cheap: Qt containers share their data until changed.
    // Used to save in the background while editing continues.
    std::unique_ptr<Project> snapshotForSave() const;

    UndoStack* undoStack() { return &m_undo; }
    Timeline* timeline() { return &m_timeline; }
    const Timeline* timeline() const { return &m_timeline; }

    // Revision increases on every content change; used by autosave and the
    // "modified" indicator.
    quint64 revision() const { return m_revision; }
    bool isModified() const { return m_revision != m_savedRevision; }
    void markSaved();
    void markModified();

signals:
    void mediaAboutToBeInserted(int index);
    void mediaInserted(int index);
    void mediaAboutToBeRemoved(int index);
    void mediaRemoved(int index);
    void mediaChanged(int index);
    void settingsChanged();
    void filePathChanged();
    void modifiedChanged(bool modified);

private:
    void touch();

    QString m_id;
    ProjectSettings m_settings;
    QString m_filePath;
    QDateTime m_created;
    QVector<MediaItem> m_media;
    QByteArray m_workspaceState;
    UndoStack m_undo;
    Timeline m_timeline;
    quint64 m_revision = 0;
    quint64 m_savedRevision = 0;
};

} // namespace mf
