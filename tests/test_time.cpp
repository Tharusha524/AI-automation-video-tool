#include "Flicks.h"

#include <gtest/gtest.h>

using namespace mf;

TEST(Time, StandardFrameRatesAreExact)
{
    const Rational rates[] = {{24, 1}, {25, 1}, {30, 1}, {50, 1}, {60, 1}, {24000, 1001}, {30000, 1001}, {60000, 1001}};
    for (const Rational r : rates) {
        const Flicks fd = time::frameDuration(r);
        // frameDuration * fps must equal exactly one second worth of flicks.
        EXPECT_EQ(fd * r.num, kFlicksPerSecond * r.den) << r.num << "/" << r.den;
        // Round trip for a whole hour of frames.
        for (std::int64_t f : {0LL, 1LL, 59LL, 1799LL, 107892LL, 215784LL}) {
            EXPECT_EQ(time::flicksToFrame(time::frameToFlicks(f, r), r), f);
        }
    }
}

TEST(Time, FrameContainingTimeIsFloor)
{
    const Rational fps{25, 1};
    const Flicks fd = time::frameDuration(fps);
    EXPECT_EQ(time::flicksToFrame(fd * 10 + fd - 1, fps), 10);
    EXPECT_EQ(time::flicksToFrame(-1, fps), -1);
}

TEST(Time, TimeBaseConversion)
{
    EXPECT_EQ(time::fromTimeBase(90000, 1, 90000), kFlicksPerSecond);
    EXPECT_EQ(time::fromTimeBase(1000, 1, 1000), kFlicksPerSecond);
    EXPECT_EQ(time::fromTimeBase(2'500'000, 1, 1'000'000), kFlicksPerSecond * 5 / 2);
    EXPECT_EQ(time::fromTimeBase(5, 0, 1), 0);
}

TEST(Time, Timecode)
{
    const Rational fps{30, 1};
    EXPECT_EQ(time::toTimecode(0, fps), QStringLiteral("00:00:00:00"));
    EXPECT_EQ(time::toTimecode(time::frameToFlicks(30 * 3661 + 7, fps), fps), QStringLiteral("01:01:01:07"));
    EXPECT_EQ(time::toTimecode(time::frameToFlicks(29, {30000, 1001}), {30000, 1001}), QStringLiteral("00:00:00:29"));
}

TEST(Time, DisplayDuration)
{
    EXPECT_EQ(time::toDisplayDuration(time::fromSeconds(7)), QStringLiteral("0:07"));
    EXPECT_EQ(time::toDisplayDuration(time::fromSeconds(65)), QStringLiteral("1:05"));
    EXPECT_EQ(time::toDisplayDuration(time::fromSeconds(3723)), QStringLiteral("1:02:03"));
}

TEST(Time, NormalizeFps)
{
    EXPECT_EQ(time::normalizeFps(29.97002997), (Rational{30000, 1001}));
    EXPECT_EQ(time::normalizeFps(23.976), (Rational{24000, 1001}));
    EXPECT_EQ(time::normalizeFps(25.0), (Rational{25, 1}));
    EXPECT_EQ(time::normalizeFps(12.5), (Rational{12500, 1000}));
    EXPECT_FALSE(time::normalizeFps(0.0).isValid());
}
