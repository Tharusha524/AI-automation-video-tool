#include "Project.h"
#include "ProjectCommands.h"
#include "ProjectStore.h"
#include "TimelineCommands.h"

#include <QDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace mf;

namespace {
constexpr Flicks S = kFlicksPerSecond;

Clip clip(const QString& id, Flicks start, Flicks dur, Flicks in = 0, const QString& link = {})
{
    Clip c;
    c.id = id;
    c.mediaId = QStringLiteral("m");
    c.start = start;
    c.duration = dur;
    c.sourceIn = in;
    c.linkId = link;
    return c;
}

QString layout(const QVector<Clip>& clips)
{
    QStringList parts;
    for (const Clip& c : clips)
        parts << QStringLiteral("%1[%2-%3@%4]").arg(c.id.left(2)).arg(c.start / S).arg(c.end() / S).arg(c.sourceIn / S);
    return parts.join(QLatin1Char(' '));
}

// Project with one 10 s video (with audio) and one image.
struct Fixture {
    Project p;
    QString v1, v2, a1;
    Fixture()
    {
        MediaItem vid;
        vid.id = QStringLiteral("vid");
        vid.path = QStringLiteral("D:/x/clip.mp4");
        vid.type = MediaType::Video;
        vid.info.duration = 10 * S;
        vid.info.hasVideo = vid.info.hasAudio = true;
        vid.info.frameRate = {25, 1};
        p.insertMedia(0, vid);
        MediaItem img;
        img.id = QStringLiteral("img");
        img.path = QStringLiteral("D:/x/logo.png");
        img.type = MediaType::Image;
        img.info.hasVideo = true;
        p.insertMedia(1, img);
        const auto vids = p.timeline()->trackIds(TrackType::Video);
        v1 = vids[0];
        v2 = vids[1];
        a1 = p.timeline()->trackIds(TrackType::Audio)[0];
    }
    const QVector<Clip>& clips(const QString& track) { return p.timeline()->track(track)->clips; }
};
} // namespace

TEST(TimelineEdit, OverwriteTrimsSplitsAndRemoves)
{
    QVector<Clip> clips{clip("aa", 0, 10 * S), clip("bb", 12 * S, 4 * S)};
    edit::overwrite(clips, clip("cc", 4 * S, 2 * S));
    // "aa" is split around "cc"; the right part continues at the right source offset.
    ASSERT_EQ(clips.size(), 4);
    EXPECT_EQ(clips[0].id, QStringLiteral("aa"));
    EXPECT_EQ(clips[0].end(), 4 * S);
    EXPECT_EQ(clips[1].id, QStringLiteral("cc"));
    EXPECT_EQ(clips[2].start, 6 * S);
    EXPECT_EQ(clips[2].sourceIn, 6 * S);
    EXPECT_NE(clips[2].id, QStringLiteral("aa"));
    EXPECT_EQ(clips[3].id, QStringLiteral("bb"));

    edit::overwrite(clips, clip("dd", 5 * S, 20 * S)); // swallows everything after 5 s
    EXPECT_EQ(layout(clips), QStringLiteral("aa[0-4@0] cc[4-5@0] dd[5-25@0]"));
}

TEST(TimelineEdit, SplitKeepsLinkedPairsTogether)
{
    edit::ClipLists lists;
    lists["v"] = {clip("vv", 0, 10 * S, 0, "L")};
    lists["a"] = {clip("au", 0, 10 * S, 0, "L")};
    const QStringList created = edit::split(lists, {"vv", "au"}, 4 * S);
    ASSERT_EQ(created.size(), 2);
    EXPECT_EQ(lists["v"][1].sourceIn, 4 * S);
    EXPECT_EQ(lists["v"][1].linkId, lists["a"][1].linkId) << "right halves stay linked";
    EXPECT_NE(lists["v"][1].linkId, QStringLiteral("L"));
    EXPECT_EQ(lists["v"][0].linkId, QStringLiteral("L"));
    // Splitting exactly on an edge does nothing.
    EXPECT_TRUE(edit::split(lists, {"vv"}, 0).isEmpty());
}

TEST(TimelineEdit, RippleDeleteClosesGap)
{
    edit::ClipLists lists;
    lists["t"] = {clip("aa", 0, 2 * S), clip("bb", 2 * S, 3 * S), clip("cc", 6 * S, 1 * S)};
    edit::ClipLists plain = lists;
    edit::remove(plain, {"bb"}, false);
    EXPECT_EQ(layout(plain["t"]), QStringLiteral("aa[0-2@0] cc[6-7@0]"));
    edit::remove(lists, {"bb"}, true);
    EXPECT_EQ(layout(lists["t"]), QStringLiteral("aa[0-2@0] cc[3-4@0]"));
}

TEST(TimelineEdit, MoveClampsAtZeroAndOverwrites)
{
    edit::ClipLists lists;
    lists["t"] = {clip("aa", 2 * S, 2 * S), clip("bb", 6 * S, 4 * S)};
    lists["u"] = {};
    edit::move(lists, {"aa"}, -10 * S);
    EXPECT_EQ(lists["t"][0].start, 0);
    edit::move(lists, {"aa"}, 7 * S); // lands on top of bb (7..9), cutting it in two
    ASSERT_EQ(lists["t"].size(), 3);
    EXPECT_EQ(layout({lists["t"][0], lists["t"][1]}), QStringLiteral("bb[6-7@0] aa[7-9@0]"));
    EXPECT_EQ(lists["t"][2].start, 9 * S);
    EXPECT_EQ(lists["t"][2].sourceIn, 3 * S);
    EXPECT_NE(lists["t"][2].id, QStringLiteral("bb")) << "the right piece is a new clip";
    edit::move(lists, {"aa"}, 0, {{"t", "u"}});
    EXPECT_TRUE(lists["u"].size() == 1 && lists["u"][0].id == QStringLiteral("aa"));
}

TEST(TimelineEdit, TrimRespectsMediaAndNeighbours)
{
    QVector<Clip> clips{clip("aa", 0, 4 * S, 1 * S), clip("bb", 5 * S, 2 * S)};
    const Flicks media = 6 * S; // source is 6 s long
    // End can't pass the next clip (5 s)...
    EXPECT_EQ(edit::trim(clips, "aa", edit::Edge::End, 9 * S, media, S / 25, false), 5 * S);
    // ...and start can't reveal more than 1 s of source before the in-point.
    EXPECT_EQ(edit::trim(clips, "aa", edit::Edge::Start, -3 * S, media, S / 25, false), 0);
    EXPECT_EQ(clips[0].sourceIn, 1 * S);
    // Minimum length.
    EXPECT_EQ(edit::trim(clips, "aa", edit::Edge::End, 0, media, S / 25, false), S / 25);
    // Ripple trim pushes the following clip.
    QVector<Clip> r{clip("aa", 0, 2 * S), clip("bb", 2 * S, 2 * S)};
    edit::trim(r, "aa", edit::Edge::End, 3 * S, 0, S / 25, true);
    EXPECT_EQ(layout(r), QStringLiteral("aa[0-3@0] bb[3-5@0]"));
}

TEST(TimelineEdit, Snap)
{
    const QVector<Flicks> pts{0, 5 * S, 9 * S};
    bool snapped = false;
    EXPECT_EQ(edit::snap(5 * S + S / 10, pts, S / 5, &snapped), 5 * S);
    EXPECT_TRUE(snapped);
    EXPECT_EQ(edit::snap(7 * S, pts, S / 5, &snapped), 7 * S);
    EXPECT_FALSE(snapped);
}

TEST(TimelineOps, AddMediaCreatesLinkedPairAndUndoes)
{
    Fixture f;
    const QStringList ids = timeline_ops::addMedia(f.p, "vid", f.v1, f.a1, 2 * S, 5 * S);
    ASSERT_EQ(ids.size(), 2);
    ASSERT_EQ(f.clips(f.v1).size(), 1);
    ASSERT_EQ(f.clips(f.a1).size(), 1);
    EXPECT_EQ(f.clips(f.v1)[0].duration, 10 * S);
    EXPECT_FALSE(f.clips(f.v1)[0].linkId.isEmpty());
    EXPECT_EQ(f.clips(f.v1)[0].linkId, f.clips(f.a1)[0].linkId);
    EXPECT_EQ(f.p.timeline()->duration(), 12 * S);

    // Image gets the still duration and no audio clip.
    timeline_ops::addMedia(f.p, "img", f.v2, f.a1, 0, 3 * S);
    EXPECT_EQ(f.clips(f.v2)[0].duration, 3 * S);
    EXPECT_EQ(f.clips(f.a1).size(), 1);

    f.p.undoStack()->undo();
    f.p.undoStack()->undo();
    EXPECT_EQ(f.p.timeline()->duration(), 0);
}

TEST(TimelineOps, MoveTrimDeleteActOnLinkedPartner)
{
    Fixture f;
    timeline_ops::addMedia(f.p, "vid", f.v1, f.a1, 0, 5 * S);
    const QString vId = f.clips(f.v1)[0].id;

    ASSERT_TRUE(timeline_ops::moveClips(f.p, {vId}, 3 * S, {}));
    EXPECT_EQ(f.clips(f.v1)[0].start, 3 * S);
    EXPECT_EQ(f.clips(f.a1)[0].start, 3 * S) << "audio follows video";

    ASSERT_TRUE(timeline_ops::trimClip(f.p, vId, edit::Edge::End, 7 * S, false));
    EXPECT_EQ(f.clips(f.v1)[0].end(), 7 * S);
    EXPECT_EQ(f.clips(f.a1)[0].end(), 7 * S);

    // Trimming past the media end is clamped (10 s of source).
    timeline_ops::trimClip(f.p, vId, edit::Edge::End, 100 * S, false);
    EXPECT_EQ(f.clips(f.v1)[0].duration, 10 * S);

    ASSERT_TRUE(timeline_ops::splitAt(f.p, {vId}, 5 * S));
    EXPECT_EQ(f.clips(f.v1).size(), 2);
    EXPECT_EQ(f.clips(f.a1).size(), 2);

    ASSERT_TRUE(timeline_ops::deleteClips(f.p, {f.clips(f.v1)[1].id}, true));
    EXPECT_EQ(f.clips(f.v1).size(), 1);
    EXPECT_EQ(f.clips(f.a1).size(), 1) << "linked audio half removed too";

    // Undo everything step by step back to the empty timeline.
    while (f.p.undoStack()->canUndo())
        f.p.undoStack()->undo();
    EXPECT_TRUE(f.clips(f.v1).isEmpty());
    EXPECT_TRUE(f.clips(f.a1).isEmpty());
}

TEST(TimelineOps, LockedTracksAreNotEdited)
{
    Fixture f;
    timeline_ops::addMedia(f.p, "img", f.v1, {}, 0, 4 * S);
    const QString id = f.clips(f.v1)[0].id;
    f.p.undoStack()->push(std::make_unique<TrackStateCommand>(f.p.timeline(), f.v1, false, false, true));
    EXPECT_FALSE(timeline_ops::deleteClips(f.p, {id}, false));
    EXPECT_FALSE(timeline_ops::moveClips(f.p, {id}, S, {}));
    EXPECT_EQ(f.clips(f.v1).size(), 1);
    // Moving onto a track of another type is refused.
    f.p.undoStack()->undo(); // unlock
    EXPECT_FALSE(timeline_ops::moveClips(f.p, {id}, 0, {{f.v1, f.a1}}));
}

TEST(TimelineOps, RemovingMediaRemovesItsClipsUndoably)
{
    Fixture f;
    timeline_ops::addMedia(f.p, "vid", f.v1, f.a1, 0, 5 * S);
    timeline_ops::addMedia(f.p, "img", f.v2, {}, 0, 5 * S);
    f.p.undoStack()->push(std::make_unique<RemoveMediaCommand>(&f.p, QStringList{"vid"}));
    EXPECT_TRUE(f.clips(f.v1).isEmpty());
    EXPECT_TRUE(f.clips(f.a1).isEmpty());
    EXPECT_EQ(f.clips(f.v2).size(), 1);
    f.p.undoStack()->undo();
    EXPECT_EQ(f.clips(f.v1).size(), 1);
    EXPECT_EQ(f.clips(f.a1).size(), 1);
}

TEST(TimelineStore, RoundTripAndUpgradeFromFormat1)
{
    QTemporaryDir dir;
    Fixture f;
    timeline_ops::addMedia(f.p, "vid", f.v1, f.a1, 1 * S, 5 * S);
    timeline_ops::addMedia(f.p, "img", f.v2, {}, 0, 3 * S);
    f.p.undoStack()->push(std::make_unique<TrackStateCommand>(f.p.timeline(), f.a1, true, false, false));
    const QString file = QDir(dir.path()).filePath("tl.mfproj");
    QString err;
    ASSERT_TRUE(ProjectStore::save(f.p, file, {}, &err)) << err.toStdString();

    Project q;
    const LoadResult r = ProjectStore::load(q, file);
    ASSERT_TRUE(r.ok) << r.error.toStdString();
    EXPECT_EQ(q.timeline()->tracks(), f.p.timeline()->tracks());
    EXPECT_FALSE(q.isModified());

    // Turn the file into a format-1 project (no timeline tables) and load it.
    {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", "downgrade");
        db.setDatabaseName(file);
        ASSERT_TRUE(db.open());
        QSqlQuery s(db);
        ASSERT_TRUE(s.exec("DROP TABLE clips"));
        ASSERT_TRUE(s.exec("DROP TABLE tracks"));
        ASSERT_TRUE(s.exec("UPDATE meta SET value='1' WHERE key='schema_version'"));
        db.close();
    }
    QSqlDatabase::removeDatabase("downgrade");
    Project old;
    const LoadResult r1 = ProjectStore::load(old, file);
    ASSERT_TRUE(r1.ok) << r1.error.toStdString();
    EXPECT_EQ(r1.upgradedFromSchema, 1);
    EXPECT_EQ(old.mediaCount(), 2);
    EXPECT_EQ(old.timeline()->trackIds(TrackType::Video).size(), 2) << "default tracks created";
    EXPECT_EQ(old.timeline()->duration(), 0);
}
