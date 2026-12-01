#pragma once
// Time representation for the whole engine.
//
// We store time as 64-bit integer "flicks" (1/705,600,000 of a second).
// Every common video frame rate (23.976, 24, 25, 29.97, 30, 48, 50, 59.94, 60,
// 120) and audio sample rate divides a flick count exactly, so frame positions
// never drift due to floating-point rounding.

#include <QString>
#include <cstdint>

namespace mf {

using Flicks = std::int64_t;
inline constexpr Flicks kFlicksPerSecond = 705'600'000;

struct Rational {
    int num = 0;
    int den = 1;

    constexpr bool isValid() const { return num > 0 && den > 0; }
    double toDouble() const { return isValid() ? double(num) / double(den) : 0.0; }
    friend constexpr bool operator==(const Rational&, const Rational&) = default;
};

namespace time {

Flicks fromSeconds(double seconds);
double toSeconds(Flicks t);

// Duration of one frame. Exact for all standard rates.
Flicks frameDuration(Rational fps);
Flicks frameToFlicks(std::int64_t frame, Rational fps);
// Frame that contains time t (floor).
std::int64_t flicksToFrame(Flicks t, Rational fps);

// Converts a value expressed in a stream time base (num/den seconds per tick).
Flicks fromTimeBase(std::int64_t value, int tbNum, int tbDen);

// "HH:MM:SS:FF" (non-drop-frame, nominal rate for NTSC rates).
QString toTimecode(Flicks t, Rational fps);
// Short human-readable duration: "0:07", "1:05", "1:02:03".
QString toDisplayDuration(Flicks t);

// Maps a measured rate to the canonical rational (29.97 -> 30000/1001).
Rational normalizeFps(double fps);

} // namespace time
} // namespace mf
