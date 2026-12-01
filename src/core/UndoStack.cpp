#include "UndoStack.h"

namespace mf {

UndoStack::UndoStack(QObject* parent) : QObject(parent) {}
UndoStack::~UndoStack() = default;

void UndoStack::push(std::unique_ptr<Command> cmd)
{
    if (!cmd)
        return;
    const bool wasClean = isClean();

    // Drop redo history.
    m_commands.erase(m_commands.begin() + m_index, m_commands.end());
    if (m_cleanIndex > m_index)
        m_cleanIndex = -1;

    cmd->redo();
    // Merge into the previous command when both edit the same thing.
    const bool canMerge = !m_mergeBlocked && m_index > 0 && m_index == int(m_commands.size()) &&
                          m_cleanIndex != m_index && cmd->mergeId() >= 0 &&
                          m_commands.back()->mergeId() == cmd->mergeId();
    m_mergeBlocked = false;
    if (canMerge && m_commands.back()->mergeWith(*cmd)) {
        notify(wasClean);
        return;
    }
    m_commands.push_back(std::move(cmd));
    ++m_index;

    // Enforce the limit by dropping the oldest commands.
    while (m_limit > 0 && int(m_commands.size()) > m_limit) {
        m_commands.erase(m_commands.begin());
        --m_index;
        if (m_cleanIndex >= 0)
            --m_cleanIndex; // becomes -1 when the clean command is dropped
    }
    notify(wasClean);
}

QString UndoStack::undoText() const
{
    return canUndo() ? m_commands[m_index - 1]->text() : QString();
}

QString UndoStack::redoText() const
{
    return canRedo() ? m_commands[m_index]->text() : QString();
}

void UndoStack::undo()
{
    m_mergeBlocked = true;
    if (!canUndo())
        return;
    const bool wasClean = isClean();
    --m_index;
    m_commands[m_index]->undo();
    notify(wasClean);
}

void UndoStack::redo()
{
    if (!canRedo())
        return;
    const bool wasClean = isClean();
    m_commands[m_index]->redo();
    ++m_index;
    notify(wasClean);
}

void UndoStack::clear()
{
    const bool wasClean = isClean();
    m_commands.clear();
    m_index = 0;
    m_cleanIndex = 0;
    notify(wasClean);
}

void UndoStack::setClean()
{
    const bool wasClean = isClean();
    m_cleanIndex = m_index;
    notify(wasClean);
}

void UndoStack::setLimit(int limit)
{
    m_limit = limit;
}

void UndoStack::notify(bool wasClean)
{
    emit changed();
    if (wasClean != isClean())
        emit cleanChanged(isClean());
}

} // namespace mf
