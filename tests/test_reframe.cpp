// Follow the person: the crop of a picture bigger than the canvas follows
// the main face like a camera operator.
#include "ClipAnalysis.h"
#include "Compositor.h"
#include "Project.h"
#include "Reframe.h"
#include "RenderContext.h"
#include "TalkEdit.h"

#include <QPainter>
#include <QTemporaryDir>

#include <gtest/gtest.h>

using namespace mf;

namespace {

// A landscape video's analysis with the main face at x (0..1) at each second.
ClipAnalysis facesAt(const QVector<double>& xs)
{
    ClipAnalysis a;
    a.valid = true;
    a.duration = Flicks(xs.size()) * kFlicksPerSecond;
    a.facesDone = true;
    for (int i = 0; i < xs.size(); ++i) {
        FrameFaces f;
        f.time = Flicks(i) * kFlicksPerSecond + kFlicksPerSecond / 2;
        f.count = xs[i] < 0 ? 0 : 1;
        if (xs[i] >= 0)
            f.main = QRectF(xs[i] - 0.05, 0.3, 0.1, 0.18);
        a.faces << f;
    }
    return a;
}

Clip tenSeconds()
{
    Clip c;
    c.id = QStringLiteral("c");
    c.mediaId = QStringLiteral("m");
    c.sourceIn = 0;
    c.duration = 10 * kFlicksPerSecond;
    return c;
}

const QSizeF kLandscape(1920, 1080), kVertical(1080, 1920);
const double kCover = 100.0 * 1920.0 / (1080.0 * 1080.0 / 1920.0); // landscape -> vertical: fill the height

} // namespace

TEST(Reframe, StaysOnAStillFace)
{
    Clip c = tenSeconds();
    ASSERT_TRUE(followFace(c, facesAt({0.75, 0.76, 0.75, 0.74, 0.75, 0.76, 0.75, 0.75, 0.74, 0.75}), kLandscape, kVertical, kCover));
    EXPECT_FALSE(c.props.value(prop::AnchorX).animated()) << "small movements: the camera stays still";
    // The face is a quarter to the right: 0.25 of the fitted width (1080).
    EXPECT_NEAR(c.props.value(prop::AnchorX).value, 0.25 * 1080, 1.0);
}

TEST(Reframe, FollowsWhenThePersonMoves)
{
    Clip c = tenSeconds();
    // Left for 5 s, then on the right.
    ASSERT_TRUE(followFace(c, facesAt({0.3, 0.3, 0.3, 0.3, 0.3, 0.7, 0.7, 0.7, 0.7, 0.7}), kLandscape, kVertical, kCover));
    const Property& x = c.props.value(prop::AnchorX);
    ASSERT_TRUE(x.animated());
    const double left = -0.2 * 1080, right = 0.2 * 1080;
    EXPECT_NEAR(propertyValue(c.props, prop::AnchorX, 2 * kFlicksPerSecond), left, 1.0);
    EXPECT_NEAR(propertyValue(c.props, prop::AnchorX, 9 * kFlicksPerSecond), right, 1.0);
    // The move is smooth and takes a moment (not a jump).
    const double mid = propertyValue(c.props, prop::AnchorX, x.keys[1].time + (x.keys[2].time - x.keys[1].time) / 2);
    EXPECT_GT(mid, left + 20);
    EXPECT_LT(mid, right - 20);
    EXPECT_GE(x.keys[2].time - x.keys[1].time, kFlicksPerSecond / 2);
}

TEST(Reframe, IgnoresAMomentElsewhere)
{
    Clip c = tenSeconds();
    // One second somewhere else (another face, a wrong detection): not followed.
    ASSERT_TRUE(followFace(c, facesAt({0.3, 0.3, 0.3, 0.8, 0.3, 0.3, 0.3, 0.3, 0.3, 0.3}), kLandscape, kVertical, kCover));
    EXPECT_FALSE(c.props.value(prop::AnchorX).animated());
}

TEST(Reframe, NeverPastTheEdge)
{
    Clip c = tenSeconds();
    ASSERT_TRUE(followFace(c, facesAt({0.98, 0.98, 0.98}), kLandscape, kVertical, kCover));
    const double s = kCover / 100.0, room = (1080 * s - 1080) / (2 * s);
    EXPECT_NEAR(c.props.value(prop::AnchorX).value, room, 1.0);
}

TEST(Reframe, NothingToDo)
{
    Clip c = tenSeconds();
    EXPECT_FALSE(followFace(c, facesAt({0.7, 0.7}), kLandscape, kLandscape, 100.0)) << "it fits: no room to move";
    EXPECT_FALSE(followFace(c, facesAt({-1, -1, -1}), kLandscape, kVertical, kCover)) << "no face";
    EXPECT_FALSE(c.props.contains(prop::AnchorX));
}

// A landscape talk in a vertical video: the speaker sits on the right, and
// the rendered frame shows them (not the middle of the room).
TEST(Reframe, TalkingVideoShowsTheSpeaker)
{
    QTemporaryDir dir;
    QImage room(1920, 1080, QImage::Format_RGB32);
    room.fill(QColor(40, 60, 200)); // the room: blue
    {
        QPainter p(&room);
        p.fillRect(QRect(1300, 0, 300, 1080), QColor(220, 40, 40)); // the speaker: red, on the right
    }
    const QString file = dir.filePath("talk.png");
    ASSERT_TRUE(room.save(file));
    Project p;
    ProjectSettings ps = p.settings();
    ps.width = 1080;
    ps.height = 1920;
    p.setSettings(ps);
    MediaItem m;
    m.id = QStringLiteral("talk");
    m.path = file;
    m.type = MediaType::Image;
    m.info.width = 1920;
    m.info.height = 1080;
    m.info.duration = 10 * kFlicksPerSecond;
    p.insertMedia(0, m);
    TalkInput in;
    TalkPlan plan;
    plan.segments = {{0, 4 * kFlicksPerSecond, QStringLiteral("Hello.")}};
    plan.length = 4 * kFlicksPerSecond;
    in.talks.push_back({m.id, plan});
    in.analyses.insert(m.id, facesAt({0.76, 0.76, 0.76, 0.76}));
    in.canvas = QSize(1080, 1920);
    const TalkResult r = buildTalkTracks(in, p);
    ASSERT_GT(r.duration, 0);
    p.timeline()->setTracks(r.tracks);
    Compositor comp;
    const QImage frame = comp.render(*buildRenderContext(p, {}, false), 2 * kFlicksPerSecond, QSize(270, 480));
    const QRgb middle = frame.pixel(135, 240);
    EXPECT_GT(qRed(middle), 150) << "the speaker is in the middle of the vertical frame";
    EXPECT_LT(qBlue(middle), 100);
}
