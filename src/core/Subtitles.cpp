#include "Subtitles.h"

#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace mf {

namespace {
QString stamp(Flicks t)
{
    const qint64 ms = std::max<qint64>(0, qint64(std::llround(time::toSeconds(t) * 1000.0)));
    return QStringLiteral("%1:%2:%3,%4")
        .arg(ms / 3600000, 2, 10, QLatin1Char('0'))
        .arg(ms / 60000 % 60, 2, 10, QLatin1Char('0'))
        .arg(ms / 1000 % 60, 2, 10, QLatin1Char('0'))
        .arg(ms % 1000, 3, 10, QLatin1Char('0'));
}
} // namespace

QVector<SubtitleSegment> cleanSubtitles(QVector<SubtitleSegment> segs, Flicks minDuration)
{
    static const QRegularExpression noise(QStringLiteral(R"(^\s*[\[\(][^\]\)]*[\]\)]\s*$)"));
    QVector<SubtitleSegment> out;
    std::sort(segs.begin(), segs.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
    for (SubtitleSegment s : segs) {
        s.text = s.text.simplified();
        if (s.text.isEmpty() || noise.match(s.text).hasMatch())
            continue;
        if (s.end <= s.start)
            s.end = s.start + minDuration;
        out.push_back(s);
    }
    for (int i = 0; i < out.size(); ++i) {
        const Flicks limit = i + 1 < out.size() ? out[i + 1].start : out[i].start + 100 * kFlicksPerSecond;
        if (out[i].end - out[i].start < minDuration)
            out[i].end = std::min(out[i].start + minDuration, limit);
        out[i].end = std::min(out[i].end, limit);
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const auto& s) { return s.end <= s.start; }), out.end());
    return out;
}

QString toSrt(const QVector<SubtitleSegment>& segs)
{
    QString out;
    for (int i = 0; i < segs.size(); ++i)
        out += QStringLiteral("%1\n%2 --> %3\n%4\n\n").arg(i + 1).arg(stamp(segs[i].start), stamp(segs[i].end), segs[i].text);
    return out;
}

QVector<SubtitleSegment> fromSrt(const QString& text)
{
    QVector<SubtitleSegment> out;
    static const QRegularExpression times(
        QStringLiteral(R"((\d+):(\d+):(\d+)[,.](\d+)\s*-->\s*(\d+):(\d+):(\d+)[,.](\d+))"));
    const QStringList blocks = QString(text).replace(QStringLiteral("\r\n"), QStringLiteral("\n"))
                                   .split(QRegularExpression(QStringLiteral("\n\\s*\n")), Qt::SkipEmptyParts);
    for (const QString& b : blocks) {
        const QStringList lines = b.split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const auto m = times.match(lines[i]);
            if (!m.hasMatch())
                continue;
            auto t = [&](int k) {
                return time::fromSeconds(m.captured(k).toInt() * 3600.0 + m.captured(k + 1).toInt() * 60.0 +
                                         m.captured(k + 2).toInt() + m.captured(k + 3).toInt() / 1000.0);
            };
            SubtitleSegment s;
            s.start = t(1);
            s.end = t(5);
            s.text = lines.mid(i + 1).join(QLatin1Char('\n')).trimmed();
            out.push_back(s);
            break;
        }
    }
    return out;
}

} // namespace mf
