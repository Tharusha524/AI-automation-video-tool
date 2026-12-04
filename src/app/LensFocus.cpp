#include "LensFocus.h"

#include "FrameWriter.h"
#include "PortraitAnimator.h"
#include "PortraitMotion.h"
#include "VideoDecoder.h"

#include <QMutex>
#include <QObject>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <deque>
#include <thread>

namespace mf {

namespace {
// The depth model's input (long side): a picture gets more detail; a video's
// maps are made many times a second, and soft maps need no more.
constexpr int kPictureDepth = 364, kVideoDepth = 182;

struct Measured {
    std::vector<float> depth; // 0 (far) .. 1 (near), at the map size
    double pivot = -1;        // the person's depth
};

// The slow part (thread-safe): depth and where the person is.
Measured measure(AiService& ai, const QString& depthModel, const QString& peopleModel, const QImage& picture, QSize size,
                 int depthInput, QString* err)
{
    Measured m;
    const QImage shrunk = picture.size() == size ? picture : picture.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    m.depth = depthMap(ai, depthModel, shrunk, err, depthInput);
    if (m.depth.size() < size_t(size.width()) * size.height()) {
        m.depth.clear();
        return m;
    }
    // The person's depth: the median where the people model sees a person
    // (or, without one, the near part of the picture).
    if (!peopleModel.isEmpty()) {
        QImage alpha = ai.segmentPeople(peopleModel, shrunk);
        if (!alpha.isNull()) {
            alpha = alpha.convertToFormat(QImage::Format_Grayscale8);
            if (alpha.size() != size)
                alpha = alpha.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            std::vector<float> on;
            for (int y = 0; y < size.height(); ++y) {
                const uchar* a = alpha.constScanLine(y);
                for (int x = 0; x < size.width(); ++x)
                    if (a[x] > 128)
                        on.push_back(m.depth[size_t(y) * size.width() + x]);
            }
            if (on.size() > m.depth.size() / 100) {
                std::nth_element(on.begin(), on.begin() + ptrdiff_t(on.size() / 2), on.end());
                m.pivot = on[on.size() / 2];
            }
        }
    }
    if (m.pivot < 0)
        m.pivot = portrait::pivotDepth(m.depth, size);
    return m;
}

QImage toMap(const Measured& m, QSize size, double* pivot)
{
    double p = m.pivot;
    if (pivot) {
        if (*pivot >= 0)
            p = *pivot * 0.7 + p * 0.3; // the focus moves slowly, like a camera's
        *pivot = p;
    }
    const std::vector<float> f = portrait::focusFromDepth(m.depth, p);
    QImage map(size, QImage::Format_Grayscale8);
    for (int y = 0; y < size.height(); ++y) {
        uchar* row = map.scanLine(y);
        for (int x = 0; x < size.width(); ++x)
            row[x] = uchar(std::lround(f[size_t(y) * size.width() + x] * 255));
    }
    return map;
}
} // namespace

QImage focusMapOf(AiService& ai, const QString& depthModel, const QString& peopleModel, const QImage& picture, QSize size,
                  QString* err, double* pivot)
{
    if (picture.isNull() || size.isEmpty())
        return {};
    const Measured m = measure(ai, depthModel, peopleModel, picture, size, kPictureDepth, err);
    return m.depth.empty() ? QImage() : toMap(m, size, pivot);
}

VideoMatteResult focusMapVideo(AiService& ai, const QString& depthModel, const QString& peopleModel, const QString& videoPath,
                               const QString& outPath, int longSide, const std::function<void(int)>& progress,
                               const std::atomic<bool>* cancel)
{
    VideoMatteResult r;
    VideoDecoder dec;
    QString err;
    if (!dec.open(videoPath, std::clamp(int(std::thread::hardware_concurrency()), 2, 8), &err)) {
        r.error = err.isEmpty() ? QObject::tr("Cannot open the video.") : err;
        return r;
    }
    const Rational fps = dec.frameRate().isValid() ? dec.frameRate() : Rational{30, 1};
    // About 8 maps a second: the blur is soft and changes slowly.
    const int step = std::max(1, int(std::lround(double(fps.num) / fps.den / 8.0)));
    const Rational outFps{fps.num, fps.den * step};
    const Flicks fd = time::frameDuration(fps);
    const int frames = std::max(1, int(dec.duration() / fd));
    QSize size = dec.displaySize();
    if (size.width() > longSide || size.height() > longSide)
        size = size.scaled(QSize(longSide, longSide), Qt::KeepAspectRatio);
    size = QSize(std::max(2, size.width() & ~1), std::max(2, size.height() & ~1));
    FrameWriter out;
    if (!out.open(outPath, size, outFps, false, &err)) {
        r.error = err;
        return r;
    }
    double pivot = -1;
    QImage prevMap;
    int written = 0;
    // The depth runs on two threads while the video is decoded; the maps are
    // finished and written in order (the focus and the steadying need the last one).
    QThreadPool pool;
    pool.setMaxThreadCount(2);
    struct Pending {
        QFuture<Measured> measured;
        int index;
    };
    std::deque<Pending> pending;
    QString jobError;
    QMutex errorLock;
    auto writeOne = [&]() -> bool {
        Pending p = std::move(pending.front());
        pending.pop_front();
        const Measured m = p.measured.result();
        if (m.depth.empty()) {
            QMutexLocker lock(&errorLock);
            r.error = jobError.isEmpty() ? QObject::tr("The depth model did not work.") : jobError;
            return false;
        }
        QImage map = toMap(m, size, &pivot);
        // Steadier: a part of the last map (each map is measured on its own,
        // which would make the blur shimmer).
        QImage rgb(size, QImage::Format_RGB32);
        for (int y = 0; y < size.height(); ++y) {
            uchar* mp = map.scanLine(y);
            const uchar* pm = prevMap.isNull() ? nullptr : prevMap.constScanLine(y);
            QRgb* row = reinterpret_cast<QRgb*>(rgb.scanLine(y));
            for (int x = 0; x < size.width(); ++x) {
                const int v = pm ? (mp[x] * 3 + pm[x] * 2 + 2) / 5 : mp[x];
                mp[x] = uchar(v);
                row[x] = qRgb(v, v, v);
            }
        }
        prevMap = map;
        if (!out.write(rgb, &err)) {
            r.error = err;
            return false;
        }
        ++written;
        if (progress)
            progress(int(100.0 * std::min(frames, p.index + step) / frames));
        return true;
    };
    for (int i = 0; i < frames; i += step) {
        if (cancel && cancel->load()) {
            pool.waitForDone();
            r.cancelled = true;
            return r; // the writer removes the unfinished file
        }
        const QImage frame = dec.frameAt(Flicks(i) * fd + fd * step / 2, size);
        if (frame.isNull())
            break;
        pending.push_back({QtConcurrent::run(&pool, [&ai, &jobError, &errorLock, depthModel, peopleModel, frame, size] {
                               QString e;
                               Measured m = measure(ai, depthModel, peopleModel, frame, size, kVideoDepth, &e);
                               if (m.depth.empty()) {
                                   QMutexLocker lock(&errorLock);
                                   jobError = e;
                               }
                               return m;
                           }),
                           i});
        if (pending.size() >= 3 && !writeOne()) {
            pool.waitForDone();
            return r;
        }
    }
    while (!pending.empty())
        if (!writeOne()) {
            pool.waitForDone();
            return r;
        }
    if (written == 0) {
        r.error = QObject::tr("Could not read the video.");
        return r;
    }
    if (!out.finish(&err)) {
        r.error = err;
        return r;
    }
    r.frames = written;
    r.ok = true;
    return r;
}

} // namespace mf
