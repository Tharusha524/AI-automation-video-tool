#include "Project.h"

#include <QUuid>

#include <algorithm>

namespace mf {

Project::Project(QObject* parent)
    : QObject(parent)
    , m_id(QUuid::createUuid().toString(QUuid::WithoutBraces))
    , m_created(QDateTime::currentDateTimeUtc())
{
    m_timeline.setTracks(Timeline::defaultTracks());
    connect(&m_timeline, &Timeline::changed, this, [this] { touch(); });
    m_savedRevision = m_revision; // a fresh project is not "modified"
}

Project::~Project() = default;

void Project::setSettings(const ProjectSettings& s)
{
    if (s == m_settings)
        return;
    m_settings = s;
    touch();
    emit settingsChanged();
}

void Project::setFilePath(const QString& path)
{
    if (path == m_filePath)
        return;
    m_filePath = path;
    emit filePathChanged();
}

int Project::indexOfMedia(const QString& id) const
{
    for (int i = 0; i < m_media.size(); ++i)
        if (m_media[i].id == id)
            return i;
    return -1;
}

const MediaItem* Project::findMedia(const QString& id) const
{
    const int i = indexOfMedia(id);
    return i >= 0 ? &m_media[i] : nullptr;
}

const MediaItem* Project::findMediaByPath(const QString& path) const
{
    const QString key = mediaPathKey(path);
    for (const MediaItem& m : m_media)
        if (mediaPathKey(m.path) == key)
            return &m;
    return nullptr;
}

int Project::missingMediaCount() const
{
    int n = 0;
    for (const MediaItem& m : m_media)
        n += m.missing ? 1 : 0;
    return n;
}

void Project::insertMedia(int index, const MediaItem& item)
{
    index = std::clamp(index, 0, int(m_media.size()));
    emit mediaAboutToBeInserted(index);
    m_media.insert(index, item);
    touch();
    emit mediaInserted(index);
}

MediaItem Project::takeMedia(int index)
{
    Q_ASSERT(index >= 0 && index < m_media.size());
    emit mediaAboutToBeRemoved(index);
    MediaItem item = m_media.takeAt(index);
    touch();
    emit mediaRemoved(index);
    return item;
}

void Project::updateMedia(const MediaItem& item)
{
    const int i = indexOfMedia(item.id);
    if (i < 0)
        return;
    m_media[i] = item;
    touch();
    emit mediaChanged(i);
}

void Project::markSaved()
{
    const bool was = isModified();
    m_savedRevision = m_revision;
    if (was)
        emit modifiedChanged(false);
}

void Project::markModified()
{
    touch();
}

void Project::touch()
{
    const bool was = isModified();
    ++m_revision;
    if (!was)
        emit modifiedChanged(true);
}

std::unique_ptr<Project> Project::snapshotForSave() const
{
    auto p = std::make_unique<Project>();
    p->setId(id());
    p->setSettings(settings());
    p->setCreated(created());
    p->setFilePath(filePath());
    p->setWorkspaceState(workspaceState());
    const QVector<MediaItem> items = media();
    for (int i = 0; i < items.size(); ++i)
        p->insertMedia(i, items[i]);
    p->timeline()->setTracks(timeline()->tracks());
    return p;
}

} // namespace mf
