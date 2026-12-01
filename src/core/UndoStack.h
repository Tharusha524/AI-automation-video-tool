#pragma once
// Minimal, GUI-independent undo stack. Every user edit is a Command, so the
// automatic video generator (Phase 6) can produce fully undoable edits too.

#include <QObject>
#include <QString>

#include <memory>
#include <vector>

namespace mf {

class Command {
public:
    virtual ~Command() = default;
    virtual QString text() const = 0;
    virtual void redo() = 0;
    virtual void undo() = 0;
    // Commands with the same non-negative mergeId may be combined into one
    // undo step (e.g. dragging a value). Return true if `next` was absorbed;
    // `next` has already been executed when this is called.
    virtual int mergeId() const { return -1; }
    virtual bool mergeWith(const Command& next) { Q_UNUSED(next); return false; }
};

class UndoStack : public QObject {
    Q_OBJECT
public:
    explicit UndoStack(QObject* parent = nullptr);
    ~UndoStack() override;

    // Executes cmd->redo() and records it. Discards any redo history.
    void push(std::unique_ptr<Command> cmd);
    // Prevents the next push from merging with the current top command.
    void breakMerge() { m_mergeBlocked = true; }

    bool canUndo() const { return m_index > 0; }
    bool canRedo() const { return m_index < int(m_commands.size()); }
    QString undoText() const;
    QString redoText() const;

    void undo();
    void redo();
    void clear();

    void setClean();
    bool isClean() const { return m_cleanIndex == m_index; }

    void setLimit(int limit);
    int limit() const { return m_limit; }
    int count() const { return int(m_commands.size()); }
    int index() const { return m_index; }

signals:
    void changed();
    void cleanChanged(bool clean);

private:
    void notify(bool wasClean);

    std::vector<std::unique_ptr<Command>> m_commands;
    int m_index = 0;      // number of applied commands
    int m_cleanIndex = 0; // -1 means the clean state is no longer reachable
    int m_limit = 500;
    bool m_mergeBlocked = false;
};

} // namespace mf
