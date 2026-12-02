#include "VideoMatte.h"

#include "FrameWriter.h"
#include "VideoDecoder.h"

#include <QObject>

#include <cmath>

namespace mf {

VideoMatteResult matteVideo(AiService& ai, const QString& modelPath, const QString& videoPath, Flicks from, Flicks span,
                            const QString& outPath, QSize maxSize, const std::function<void(int)>& progress,
                            const std::atomic<bool>* cancel, bool people)
{
    VideoMatteResult r;
    VideoDecoder dec;
    QString err;
    if (!dec.open(videoPath, 2, &err)) {
        r.error = err.isEmpty() ? QObject::tr("Cannot open the video.") : err;
        return r;
    }
    const Rational fps = dec.frameRate().isValid() ? dec.frameRate() : Rational{30, 1};
    const Flicks fd = time::frameDuration(fps);
    from = std::clamp<Flicks>(from, 0, std::max<Flicks>(0, dec.duration() - fd));
    span = std::min(span, dec.duration() - from);
    const int frames = std::max(1, int(std::llround(double(span) / double(fd))));
    QSize size = dec.displaySize();
    if (!maxSize.isEmpty() && (size.width() > maxSize.width() || size.height() > maxSize.height()))
        size = size.scaled(maxSize, Qt::KeepAspectRatio);
    FrameWriter out;
    if (!out.open(outPath, size, fps, true, &err)) {
        r.error = err;
        return r;
    }
    QImage prevAlpha, prevGray;
    for (int i = 0; i < frames; ++i) {
        if (cancel && cancel->load()) {
            r.cancelled = true;
            return r; // the writer removes the unfinished file
        }
        const QImage frame = dec.frameAt(from + Flicks(i) * fd, size);
        if (frame.isNull()) {
            r.error = QObject::tr("Could not read frame %1 of the video.").arg(i + 1);
            return r;
        }
        QImage cut;
        if (people) {
            const QImage alpha = ai.segmentPeople(modelPath, frame, &err);
            if (alpha.isNull()) {
                r.error = err;
                return r;
            }
            cut = frame.convertToFormat(QImage::Format_ARGB32);
            // Steadier edges: where the picture didn't change since the last
            // frame, blend with the last matte (no flicker); where it moved,
            // use the new one (no ghosting).
            const QImage gray = frame.convertToFormat(QImage::Format_Grayscale8);
            for (int y = 0; y < cut.height(); ++y) {
                QRgb* row = reinterpret_cast<QRgb*>(cut.scanLine(y));
                const uchar* a = alpha.constScanLine(y);
                const uchar* pa = prevAlpha.isNull() ? nullptr : prevAlpha.constScanLine(y);
                const uchar* g = gray.constScanLine(y);
                const uchar* pg = prevGray.isNull() ? nullptr : prevGray.constScanLine(y);
                for (int x = 0; x < cut.width(); ++x) {
                    int v = a[x];
                    if (pa && pg && std::abs(int(g[x]) - int(pg[x])) < 12)
                        v = (v + pa[x] + 1) / 2;
                    row[x] = qRgba(qRed(row[x]), qGreen(row[x]), qBlue(row[x]), v);
                }
            }
            prevGray = gray;
        } else {
            cut = ai.removeBackground(modelPath, frame, &err);
            if (cut.isNull()) {
                r.error = err;
                return r;
            }
        }
        cut = cut.convertToFormat(QImage::Format_ARGB32);
        // Steadier edges: a little of the previous frame's matte (each frame is
        // cut out on its own, which makes edges shimmer).
        QImage alpha(cut.size(), QImage::Format_Grayscale8);
        for (int y = 0; y < cut.height(); ++y) {
            QRgb* row = reinterpret_cast<QRgb*>(cut.scanLine(y));
            uchar* a = alpha.scanLine(y);
            const uchar* p = prevAlpha.isNull() ? nullptr : prevAlpha.constScanLine(y);
            for (int x = 0; x < cut.width(); ++x) {
                int v = qAlpha(row[x]);
                if (p && !people) // (people mode is steadied above)
                    v = (v * 3 + p[x] + 2) / 4;
                a[x] = uchar(v);
                row[x] = qRgba(qRed(row[x]), qGreen(row[x]), qBlue(row[x]), v);
            }
        }
        prevAlpha = alpha;
        if (!out.write(cut, &err)) {
            r.error = err;
            return r;
        }
        if (progress)
            progress(int(100.0 * (i + 1) / frames));
    }
    if (!out.finish(&err)) {
        r.error = err;
        return r;
    }
    r.frames = frames;
    r.ok = true;
    return r;
}

} // namespace mf
