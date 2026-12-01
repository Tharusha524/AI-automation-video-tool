#include "Flicks.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace mf::time {

Flicks fromSeconds(double seconds)
{
    return static_cast<Flicks>(std::llround(seconds * double(kFlicksPerSecond)));
}

double toSeconds(Flicks t)
{
    return double(t) / double(kFlicksPerSecond);
}

Flicks frameDuration(Rational fps)
{
    if (!fps.isValid())
        return 0;
    const std::int64_t n = kFlicksPerSecond * fps.den;
    if (n % fps.num == 0)
        return n / fps.num;
    return static_cast<Flicks>(std::llround(double(n) / fps.num));
}

Flicks frameToFlicks(std::int64_t frame, Rational fps)
{
    if (!fps.isValid())
        return 0;
    const std::int64_t n = kFlicksPerSecond * fps.den;
    if (n % fps.num == 0)
        return frame * (n / fps.num);
    return static_cast<Flicks>(std::llround(double(frame) * double(n) / fps.num));
}

std::int64_t flicksToFrame(Flicks t, Rational fps)
{
    if (!fps.isValid())
        return 0;
    const std::int64_t n = kFlicksPerSecond * fps.den;
    if (n % fps.num == 0) {
        const Flicks fd = n / fps.num;
        if (t >= 0)
            return t / fd;
        return -((-t + fd - 1) / fd);
    }
    return static_cast<std::int64_t>(std::floor(double(t) * fps.num / double(n) + 1e-9));
}

Flicks fromTimeBase(std::int64_t value, int tbNum, int tbDen)
{
    if (tbNum <= 0 || tbDen <= 0)
        return 0;
    const std::int64_t scaled = kFlicksPerSecond * tbNum;
    if (scaled % tbDen == 0)
        return value * (scaled / tbDen);
    return static_cast<Flicks>(std::llround(double(value) * double(scaled) / double(tbDen)));
}

QString toTimecode(Flicks t, Rational fps)
{
    if (!fps.isValid())
        return QStringLiteral("--:--:--:--");
    const bool negative = t < 0;
    const std::int64_t frames = flicksToFrame(negative ? -t : t, fps);
    const std::int64_t nominal = std::max<std::int64_t>(1, std::llround(fps.toDouble()));
    const std::int64_t ff = frames % nominal;
    const std::int64_t totalSeconds = frames / nominal;
    const std::int64_t ss = totalSeconds % 60;
    const std::int64_t mm = (totalSeconds / 60) % 60;
    const std::int64_t hh = totalSeconds / 3600;
    const int ffWidth = nominal > 99 ? 3 : 2;
    return QStringLiteral("%1%2:%3:%4:%5")
        .arg(negative ? QStringLiteral("-") : QString())
        .arg(hh, 2, 10, QLatin1Char('0'))
        .arg(mm, 2, 10, QLatin1Char('0'))
        .arg(ss, 2, 10, QLatin1Char('0'))
        .arg(ff, ffWidth, 10, QLatin1Char('0'));
}

QString toDisplayDuration(Flicks t)
{
    if (t < 0)
        t = 0;
    const std::int64_t totalSeconds = std::llround(toSeconds(t));
    const std::int64_t s = totalSeconds % 60;
    const std::int64_t m = (totalSeconds / 60) % 60;
    const std::int64_t h = totalSeconds / 3600;
    if (h > 0)
        return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

Rational normalizeFps(double fps)
{
    if (!(fps > 0.0))
        return {};
    struct Known { double value; Rational r; };
    static const Known known[] = {
        {23.976, {24000, 1001}}, {29.97, {30000, 1001}}, {47.952, {48000, 1001}},
        {59.94, {60000, 1001}}, {119.88, {120000, 1001}},
    };
    for (const auto& k : known) {
        if (std::abs(fps - k.value) < 0.01)
            return k.r;
    }
    const double rounded = std::round(fps);
    if (std::abs(fps - rounded) < 0.001)
        return {int(rounded), 1};
    return {int(std::llround(fps * 1000.0)), 1000};
}

} // namespace mf::time
