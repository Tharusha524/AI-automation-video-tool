#pragma once

#include "Project.h"

#include <QHash>
#include <QStringList>
#include <QVector>

#include <utility>

namespace mf {

class AddMediaCommand : public Command {
public:
    AddMediaCommand(Project* project, QVector<MediaItem> items);
    QString text() const override;
    void redo() override;
    void undo() override;

private:
    Project* m_project;
    QVector<MediaItem> m_items;
};

class RemoveMediaCommand : public Command {
public:
    RemoveMediaCommand(Project* project, QStringList ids);
    QString text() const override;
    void redo() override;
    void undo() override;

private:
    Project* m_project;
    QStringList m_ids;
    QVector<std::pair<int, MediaItem>> m_removed; // ascending index order
    QHash<QString, QVector<Clip>> m_clipsBefore;  // timeline clips using the media
};

// Groups several commands into one undo step.
class MacroCommand : public Command {
public:
    explicit MacroCommand(QString text) : m_text(std::move(text)) {}
    void add(std::unique_ptr<Command> cmd) { m_children.push_back(std::move(cmd)); }
    int size() const { return int(m_children.size()); }
    QString text() const override { return m_text; }
    void redo() override
    {
        for (auto& c : m_children)
            c->redo();
    }
    void undo() override
    {
        for (auto it = m_children.rbegin(); it != m_children.rend(); ++it)
            (*it)->undo();
    }

private:
    QString m_text;
    std::vector<std::unique_ptr<Command>> m_children;
};

// Replaces a media item's data (path + probe info) while keeping its id,
// so anything that references the media keeps working.
class RelinkMediaCommand : public Command {
public:
    RelinkMediaCommand(Project* project, MediaItem replacement);
    QString text() const override;
    void redo() override;
    void undo() override;

private:
    Project* m_project;
    MediaItem m_new;
    MediaItem m_old;
};

} // namespace mf
