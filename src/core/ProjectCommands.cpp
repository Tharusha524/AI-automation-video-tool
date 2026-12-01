#include "ProjectCommands.h"

#include <QSet>

#include <algorithm>

namespace mf {

// ---------------------------------------------------------------- AddMedia
AddMediaCommand::AddMediaCommand(Project* project, QVector<MediaItem> items)
    : m_project(project), m_items(std::move(items))
{
}

QString AddMediaCommand::text() const
{
    return m_items.size() == 1 ? QStringLiteral("Import \"%1\"").arg(m_items.first().displayName())
                               : QStringLiteral("Import %1 Files").arg(m_items.size());
}

void AddMediaCommand::redo()
{
    for (const MediaItem& item : m_items)
        m_project->insertMedia(m_project->mediaCount(), item);
}

void AddMediaCommand::undo()
{
    for (auto it = m_items.crbegin(); it != m_items.crend(); ++it) {
        const int i = m_project->indexOfMedia(it->id);
        if (i >= 0)
            m_project->takeMedia(i);
    }
}

// ------------------------------------------------------------- RemoveMedia
RemoveMediaCommand::RemoveMediaCommand(Project* project, QStringList ids)
    : m_project(project), m_ids(std::move(ids))
{
}

QString RemoveMediaCommand::text() const
{
    return m_ids.size() == 1 ? QStringLiteral("Remove Media") : QStringLiteral("Remove %1 Media Items").arg(m_ids.size());
}

void RemoveMediaCommand::redo()
{
    // Remove timeline clips that use the media first (restored on undo).
    m_clipsBefore.clear();
    Timeline* tl = m_project->timeline();
    const QSet<QString> mediaIds(m_ids.begin(), m_ids.end());
    for (const Track& t : tl->tracks()) {
        QVector<Clip> kept;
        for (const Clip& c : t.clips)
            if (!mediaIds.contains(c.mediaId))
                kept.push_back(c);
        if (kept.size() != t.clips.size()) {
            m_clipsBefore.insert(t.id, t.clips);
            tl->replaceTrackClips(t.id, kept);
        }
    }

    m_removed.clear();
    QVector<int> indices;
    for (const QString& id : m_ids) {
        const int i = m_project->indexOfMedia(id);
        if (i >= 0)
            indices.push_back(i);
    }
    std::sort(indices.begin(), indices.end());
    for (int i : indices)
        m_removed.push_back({i, m_project->media()[i]});
    // Remove from the back so earlier indices stay valid.
    for (auto it = indices.crbegin(); it != indices.crend(); ++it)
        m_project->takeMedia(*it);
}

void RemoveMediaCommand::undo()
{
    for (const auto& [index, item] : m_removed)
        m_project->insertMedia(index, item);
    for (auto it = m_clipsBefore.cbegin(); it != m_clipsBefore.cend(); ++it)
        m_project->timeline()->replaceTrackClips(it.key(), it.value());
}

// -------------------------------------------------------------- RelinkMedia
RelinkMediaCommand::RelinkMediaCommand(Project* project, MediaItem replacement)
    : m_project(project), m_new(std::move(replacement))
{
    if (const MediaItem* old = m_project->findMedia(m_new.id))
        m_old = *old;
}

QString RelinkMediaCommand::text() const
{
    return QStringLiteral("Relink \"%1\"").arg(m_new.displayName());
}

void RelinkMediaCommand::redo()
{
    m_project->updateMedia(m_new);
}

void RelinkMediaCommand::undo()
{
    if (!m_old.id.isEmpty())
        m_project->updateMedia(m_old);
}

} // namespace mf
