#include "ProjectCommands.h"
#include "UndoStack.h"

#include <gtest/gtest.h>

using namespace mf;

namespace {
class AddCmd : public Command {
public:
    AddCmd(int& target, int amount) : m_t(target), m_a(amount) {}
    QString text() const override { return QStringLiteral("Add %1").arg(m_a); }
    void redo() override { m_t += m_a; }
    void undo() override { m_t -= m_a; }

private:
    int& m_t;
    int m_a;
};

MediaItem item(const QString& id, const QString& path)
{
    MediaItem m;
    m.id = id;
    m.path = path;
    m.type = MediaType::Image;
    return m;
}
} // namespace

TEST(UndoStack, PushUndoRedo)
{
    int v = 0;
    UndoStack s;
    s.push(std::make_unique<AddCmd>(v, 5));
    s.push(std::make_unique<AddCmd>(v, 3));
    EXPECT_EQ(v, 8);
    EXPECT_EQ(s.undoText(), QStringLiteral("Add 3"));
    s.undo();
    EXPECT_EQ(v, 5);
    EXPECT_TRUE(s.canRedo());
    s.redo();
    EXPECT_EQ(v, 8);
    s.undo();
    s.undo();
    EXPECT_EQ(v, 0);
    EXPECT_FALSE(s.canUndo());
    s.undo(); // no-op
    EXPECT_EQ(v, 0);
}

TEST(UndoStack, PushDiscardsRedoHistory)
{
    int v = 0;
    UndoStack s;
    s.push(std::make_unique<AddCmd>(v, 1));
    s.push(std::make_unique<AddCmd>(v, 2));
    s.undo();
    s.push(std::make_unique<AddCmd>(v, 10));
    EXPECT_EQ(v, 11);
    EXPECT_FALSE(s.canRedo());
    EXPECT_EQ(s.count(), 2);
}

TEST(UndoStack, CleanState)
{
    int v = 0;
    UndoStack s;
    EXPECT_TRUE(s.isClean());
    s.push(std::make_unique<AddCmd>(v, 1));
    EXPECT_FALSE(s.isClean());
    s.setClean();
    EXPECT_TRUE(s.isClean());
    s.push(std::make_unique<AddCmd>(v, 1));
    s.undo();
    EXPECT_TRUE(s.isClean());
    s.undo();
    s.push(std::make_unique<AddCmd>(v, 4)); // clean state now unreachable
    EXPECT_FALSE(s.isClean());
    s.undo();
    EXPECT_FALSE(s.isClean());
}

TEST(UndoStack, LimitDropsOldest)
{
    int v = 0;
    UndoStack s;
    s.setLimit(3);
    for (int i = 0; i < 5; ++i)
        s.push(std::make_unique<AddCmd>(v, 1));
    EXPECT_EQ(s.count(), 3);
    while (s.canUndo())
        s.undo();
    EXPECT_EQ(v, 2); // only the last 3 could be undone
}

TEST(ProjectCommands, AddAndRemoveMediaAreUndoable)
{
    Project p;
    p.undoStack()->push(std::make_unique<AddMediaCommand>(
        &p, QVector<MediaItem>{item("a", "C:/a.png"), item("b", "C:/b.png"), item("c", "C:/c.png")}));
    ASSERT_EQ(p.mediaCount(), 3);

    p.undoStack()->push(std::make_unique<RemoveMediaCommand>(&p, QStringList{"c", "a"}));
    ASSERT_EQ(p.mediaCount(), 1);
    EXPECT_EQ(p.media()[0].id, QStringLiteral("b"));

    p.undoStack()->undo(); // restore a and c at their original positions
    ASSERT_EQ(p.mediaCount(), 3);
    EXPECT_EQ(p.media()[0].id, QStringLiteral("a"));
    EXPECT_EQ(p.media()[1].id, QStringLiteral("b"));
    EXPECT_EQ(p.media()[2].id, QStringLiteral("c"));

    p.undoStack()->undo(); // undo import
    EXPECT_EQ(p.mediaCount(), 0);
    p.undoStack()->redo();
    EXPECT_EQ(p.mediaCount(), 3);
}

TEST(ProjectCommands, RelinkKeepsIdentityAndUndoes)
{
    Project p;
    p.insertMedia(0, item("x", "C:/old/clip.png"));
    MediaItem n = item("x", "D:/new/clip.png");
    p.undoStack()->push(std::make_unique<RelinkMediaCommand>(&p, n));
    EXPECT_EQ(p.findMedia("x")->path, QStringLiteral("D:/new/clip.png"));
    p.undoStack()->undo();
    EXPECT_EQ(p.findMedia("x")->path, QStringLiteral("C:/old/clip.png"));
}

TEST(ProjectCommands, MacroIsOneUndoStep)
{
    Project p;
    p.insertMedia(0, item("a", "C:/a.png"));
    p.insertMedia(1, item("b", "C:/b.png"));
    auto macro = std::make_unique<MacroCommand>(QStringLiteral("Relink 2"));
    macro->add(std::make_unique<RelinkMediaCommand>(&p, item("a", "D:/a.png")));
    macro->add(std::make_unique<RelinkMediaCommand>(&p, item("b", "D:/b.png")));
    p.undoStack()->push(std::move(macro));
    EXPECT_EQ(p.findMedia("a")->path, QStringLiteral("D:/a.png"));
    EXPECT_EQ(p.findMedia("b")->path, QStringLiteral("D:/b.png"));
    p.undoStack()->undo();
    EXPECT_EQ(p.findMedia("a")->path, QStringLiteral("C:/a.png"));
    EXPECT_EQ(p.findMedia("b")->path, QStringLiteral("C:/b.png"));
}

TEST(Project, ModifiedTracking)
{
    Project p;
    EXPECT_FALSE(p.isModified());
    p.insertMedia(0, item("a", "C:/a.png"));
    EXPECT_TRUE(p.isModified());
    p.markSaved();
    EXPECT_FALSE(p.isModified());
    ProjectSettings s = p.settings();
    s.name = QStringLiteral("Renamed");
    p.setSettings(s);
    EXPECT_TRUE(p.isModified());
}
