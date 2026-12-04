#include "PortraitAnimator.h"

#include "AudioDecoder.h"
#include "FrameWriter.h"
#include "SceneDetect.h"

#include <QDir>
#include <QFileInfo>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace mf {

using namespace portrait;

namespace {

// RGB 0..1, channels first (as the models expect).
std::vector<float> toTensor(const QImage& img)
{
    const QImage rgb = img.convertToFormat(QImage::Format_RGB32);
    const int w = rgb.width(), h = rgb.height();
    std::vector<float> t(size_t(3) * w * h);
    for (int y = 0; y < h; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(rgb.constScanLine(y));
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            t[i] = qRed(row[x]) / 255.0f;
            t[size_t(w) * h + i] = qGreen(row[x]) / 255.0f;
            t[size_t(2) * w * h + i] = qBlue(row[x]) / 255.0f;
        }
    }
    return t;
}

QImage fromTensor(const std::vector<float>& t, int w, int h)
{
    QImage img(w, h, QImage::Format_RGB32);
    if (t.size() < size_t(3) * w * h)
        return {};
    auto c = [](float v) { return int(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    for (int y = 0; y < h; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            row[x] = qRgb(c(t[i]), c(t[size_t(w) * h + i]), c(t[size_t(2) * w * h + i]));
        }
    }
    return img;
}

QImage cropped(const QImage& src, const QTransform& toCrop, int dsize)
{
    QImage out(dsize, dsize, QImage::Format_RGB32);
    out.fill(Qt::black);
    QPainter p(&out);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setTransform(toCrop);
    p.drawImage(0, 0, src);
    return out;
}

// Two pictures mixed half and half (the in-between frames).
// a and b mixed: f = 0 is a, 1 is b.
QImage mix(const QImage& a, const QImage& b, double f)
{
    QImage out = a.convertToFormat(QImage::Format_RGB32);
    const QImage bb = b.convertToFormat(QImage::Format_RGB32);
    const int wb = std::clamp(int(std::lround(f * 256)), 0, 256), wa = 256 - wb;
    for (int y = 0; y < out.height(); ++y) {
        QRgb* r = reinterpret_cast<QRgb*>(out.scanLine(y));
        const QRgb* s = reinterpret_cast<const QRgb*>(bb.constScanLine(y));
        for (int x = 0; x < out.width(); ++x)
            r[x] = qRgb((qRed(r[x]) * wa + qRed(s[x]) * wb + 128) >> 8, (qGreen(r[x]) * wa + qGreen(s[x]) * wb + 128) >> 8,
                        (qBlue(r[x]) * wa + qBlue(s[x]) * wb + 128) >> 8);
    }
    return out;
}

// How loud the voice is per frame (0..1, the loud parts near 1).
QVector<double> loudnessPerFrame(const std::vector<float>& samples16k, int frames, double fps)
{
    QVector<double> rms(frames, 0);
    const int per = std::max(1, int(16000 / fps));
    for (int i = 0; i < frames; ++i) {
        double s = 0;
        int n = 0;
        for (int j = i * per; j < std::min<int>(int(samples16k.size()), (i + 1) * per); ++j, ++n)
            s += double(samples16k[size_t(j)]) * samples16k[size_t(j)];
        rms[i] = n ? std::sqrt(s / n) : 0;
    }
    QVector<double> sorted = rms;
    std::sort(sorted.begin(), sorted.end());
    const double loud = std::max(1e-4, sorted.value(int(sorted.size() * 0.9)));
    for (double& v : rms)
        v = std::clamp((v / loud - 0.08) / 0.92, 0.0, 1.0); // quiet -> closed
    return rms;
}

} // namespace

QStringList portraitModelFiles()
{
    return {QStringLiteral("appearance_feature_extractor.onnx"), QStringLiteral("motion_extractor.onnx"),
            QStringLiteral("warping_spade.onnx"),                 QStringLiteral("stitching.onnx"),
            QStringLiteral("stitching_eye.onnx"),                 QStringLiteral("stitching_lip.onnx"),
            QStringLiteral("landmark.onnx"),                      QStringLiteral("mask_template.png")};
}

std::vector<float> depthMap(AiService& ai, const QString& model, const QImage& src, QString* err, int longSide)
{
    // Both sides multiples of 14; ImageNet colours.
    const double k = double(std::max(14, longSide)) / std::max(src.width(), src.height());
    const int w = std::max(14, int(std::lround(src.width() * k / 14)) * 14);
    const int h = std::max(14, int(std::lround(src.height() * k / 14)) * 14);
    std::vector<float> in = toTensor(src.scaled(w, h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    const float mean[3] = {0.485f, 0.456f, 0.406f}, sd[3] = {0.229f, 0.224f, 0.225f};
    for (int c = 0; c < 3; ++c)
        for (size_t i = 0; i < size_t(w) * h; ++i)
            in[size_t(c) * w * h + i] = (in[size_t(c) * w * h + i] - mean[c]) / sd[c];
    const auto out = ai.runTensors(model, {{QString(), in.data(), {1, 3, h, w}}}, err);
    for (const std::vector<float>& v : out)
        if (v.size() == size_t(w) * h)
            return smoothDepth(v, w, h, src.size());
    return {};
}


VideoMatteResult animatePortrait(AiService& ai, const QString& modelDir, const QString& facesModel, const QString& imagePath,
                                 const PortraitOptions& o, const QString& outPath, const std::function<void(int)>& progress,
                                 const std::atomic<bool>* cancel)
{
    VideoMatteResult r;
    const QDir dir(modelDir);
    if (!ai.supportsTensors()) {
        r.error = QObject::tr("The AI plugin is too old for this. Please update it.");
        return r;
    }
    auto model = [&](const char* f) { return dir.filePath(QString::fromLatin1(f)); };
    QString err;
    // The picture, at most the video size (even sides for the encoder).
    QImage src(imagePath);
    if (src.isNull()) {
        r.error = QObject::tr("The picture could not be opened.");
        return r;
    }
    src = src.convertToFormat(QImage::Format_RGB32);
    const double shrink = std::max(src.width(), src.height()) > o.longSide ? double(o.longSide) / std::max(src.width(), src.height()) : 1.0;
    if (shrink < 1)
        src = src.scaled(o.longSide, o.longSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    src = src.copy(0, 0, src.width() & ~1, src.height() & ~1);
    const QSize size = src.size();
    const bool depthWanted = !o.depthModel.isEmpty();

    // 1. The face: marked by hand, or YuNet's 5 points; then LivePortrait's
    //    203 landmarks (twice: from the 5 points, then from its own answer,
    //    for a tighter crop).
    QVector<QPointF> pts;
    if (o.faceBox.isValid()) {
        const QRectF b(o.faceBox.topLeft() * shrink, o.faceBox.size() * shrink);
        pts = pointsInBox(b);
    } else if (!facesModel.isEmpty()) {
        const QVector<DetectedFace> faces = ai.detectFaces(facesModel, src, 0.6f, &err);
        if (!faces.isEmpty()) {
            const DetectedFace face = *std::max_element(faces.begin(), faces.end(), [](const DetectedFace& a, const DetectedFace& b) {
                return a.box.width() * a.box.height() < b.box.width() * b.box.height();
            });
            pts = QVector<QPointF>(face.landmarks, face.landmarks + 5);
        }
    }
    bool withFace = !pts.isEmpty();
    if (withFace)
        for (const QString& f : portraitModelFiles())
            if (!QFileInfo::exists(dir.filePath(f))) {
                r.error = QObject::tr("The LivePortrait model is incomplete: %1 is missing.").arg(f);
                return r;
            }
    QVector<QPointF> lmk;
    if (withFace) {
        auto landmarks = [&](const QVector<QPointF>& from, double scale) -> QVector<QPointF> {
            const QTransform t = cropFromLandmarks(from, scale, 0, -0.1).toCrop(224);
            const std::vector<float> in = toTensor(cropped(src, t, 224));
            const auto out = ai.runTensors(model("landmark.onnx"), {{QString(), in.data(), {1, 3, 224, 224}}}, &err);
            for (const std::vector<float>& v : out)
                if (v.size() == 406) {
                    QVector<QPointF> l;
                    const QTransform back = t.inverted();
                    for (int i = 0; i < 203; ++i)
                        l << back.map(QPointF(v[size_t(i) * 2] * 224, v[size_t(i) * 2 + 1] * 224));
                    return l;
                }
            return {};
        };
        lmk = landmarks(pts, 3.6);
        if (!lmk.isEmpty())
            lmk = landmarks(lmk, 1.5);
        if (lmk.isEmpty()) {
            r.error = err.isEmpty() ? QObject::tr("The face could not be measured.") : err;
            return r;
        }
    } else if (o.faceNeeded || !depthWanted) {
        r.error = !err.isEmpty() ? err
                                 : QObject::tr("No face was found in the picture. Mark the face yourself (for drawn "
                                               "characters), or let only the background move.");
        return r;
    } else {
        r.note = QObject::tr("No face was found: only the background moves.");
    }
    if (progress)
        progress(2);

    // 2. The background's depth (it moves in 3D around the subject).
    std::vector<float> depth;
    double pivot = 1;
    if (depthWanted) {
        depth = depthMap(ai, o.depthModel, src, &err);
        if (depth.empty()) {
            r.error = err.isEmpty() ? QObject::tr("The depth model did not answer as expected.") : err;
            return r;
        }
        QRectF faceArea;
        for (const QPointF& p : lmk)
            faceArea |= QRectF(p, QSizeF(1, 1));
        pivot = pivotDepth(depth, size, faceArea);
    }
    if (progress)
        progress(4);

    // 3. The length (with a voice: the voice's length), written at twice
    //    the made rate.
    double seconds = std::clamp(o.seconds, 1.0, 30.0);
    std::vector<float> voice;
    if (withFace && !o.voicePath.isEmpty()) {
        // As long as the voice (at most 30 s; the reader pads the rest with silence).
        AudioDecoder probe;
        const Flicks voiceLength = probe.open(o.voicePath) && probe.duration() > 0
                                       ? std::min<Flicks>(probe.duration(), Flicks(30) * kFlicksPerSecond)
                                       : Flicks(30) * kFlicksPerSecond;
        voice = extractSpeechAudio(o.voicePath, 0, voiceLength, cancel);
        if (!voice.empty())
            seconds = std::clamp(voice.size() / 16000.0, 1.0, 30.0);
    }
    const double outFps = o.fps * 2;
    const int total = std::max(4, int(std::lround(seconds * o.fps)) * 2);
    const double length = total / outFps;
    // Frame i of the video as the camera sees it.
    auto seen = [&](const QImage& img, double t) {
        return depth.empty() ? img : applyDrift(img, depth, pivot, drift(t, length, o.how));
    };
    FrameWriter writer;
    if (!writer.open(outPath, size, Rational{int(std::lround(outFps)), 1}, false, &err)) {
        r.error = err;
        return r;
    }

    if (!withFace) {
        // Only the background moves: every frame is quick.
        for (int i = 0; i < total; ++i) {
            if (cancel && cancel->load()) {
                r.cancelled = true;
                return r;
            }
            if (!writer.write(seen(src, i / outFps), &err)) {
                r.error = err;
                return r;
            }
            ++r.frames;
            if (progress)
                progress(4 + int(95.0 * (i + 1) / total));
        }
        if (!writer.finish(&err)) {
            r.error = err;
            return r;
        }
        r.ok = true;
        return r;
    }

    // 4. The face as the models see it (512 crop, 256 input).
    const QTransform toCrop = cropFromLandmarks(lmk, 2.3, 0, -0.125).toCrop(512);
    const QTransform fromCrop = toCrop.inverted();
    const std::vector<float> in256 = toTensor(cropped(src, toCrop, 512).scaled(256, 256, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    const QVector<long long> imgShape{1, 3, 256, 256};
    auto fsOut = ai.runTensors(model("appearance_feature_extractor.onnx"), {{QString(), in256.data(), imgShape}}, &err);
    auto mOut = ai.runTensors(model("motion_extractor.onnx"), {{QString(), in256.data(), imgShape}}, &err);
    const std::vector<float> fs = fsOut.value(QStringLiteral("output"));
    auto sized = [&](const char* name, size_t n) { return mOut.value(QString::fromLatin1(name)).size() == n; };
    if (fs.size() != size_t(32) * 16 * 64 * 64 || !sized("kp", 63) || !sized("exp", 63) || !sized("t", 3) ||
        !sized("scale", 1) || !sized("pitch", 66) || !sized("yaw", 66) || !sized("roll", 66)) {
        r.error = err.isEmpty() ? QObject::tr("The LivePortrait model did not answer as expected.") : err;
        return r;
    }
    Keypoints k;
    k.pitch = headDegrees(mOut.value(QStringLiteral("pitch")).data());
    k.yaw = headDegrees(mOut.value(QStringLiteral("yaw")).data());
    k.roll = headDegrees(mOut.value(QStringLiteral("roll")).data());
    std::copy_n(mOut.value(QStringLiteral("t")).data(), 3, k.t.begin());
    std::copy_n(mOut.value(QStringLiteral("exp")).data(), 63, k.exp.begin());
    std::copy_n(mOut.value(QStringLiteral("kp")).data(), 63, k.kp.begin());
    k.scale = mOut.value(QStringLiteral("scale")).front();
    const std::array<float, 63> xs = transform(k, k.pitch, k.yaw, k.roll);
    const std::array<double, 2> eyes = eyeOpen(lmk);
    const double mouth = mouthOpen(lmk);

    // Where the animated face goes back into the picture (soft edges).
    QImage maskImg(size, QImage::Format_RGB32);
    maskImg.fill(Qt::black);
    {
        QPainter p(&maskImg);
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.setTransform(fromCrop);
        p.drawImage(QRect(0, 0, 512, 512), QImage(dir.filePath(QStringLiteral("mask_template.png"))));
    }
    std::vector<float> mask(size_t(size.width()) * size.height());
    for (int y = 0; y < size.height(); ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(maskImg.constScanLine(y));
        for (int x = 0; x < size.width(); ++x)
            mask[size_t(y) * size.width() + x] = qRed(row[x]) / 255.0f;
    }

    // 5. The motion. Each made face takes seconds on a laptop, so: with a
    //    voice the face is made all along (the mouth follows every word),
    //    the frames in between mixed. Without one it makes a short loop
    //    (3 to 6 s: a sway and a blink) that plays again and again while the
    //    background drifts on over the whole clip, at 2/3 of the rate.
    const bool talking = !voice.empty();
    const int loops = talking ? 1 : std::max(1, int(std::lround(length / 4.0)));
    const double loopLength = length / loops;
    const int made = std::max(2, int(std::lround(loopLength * (talking ? o.fps : o.fps * 2 / 3))));
    const double madeFps = made / loopLength;
    const QVector<Pose> poses = motion(made, madeFps, o.how, (eyes[0] + eyes[1]) / 2,
                                       talking ? loudnessPerFrame(voice, made, madeFps) : QVector<double>{});
    auto runSmall = [&](const char* f, std::vector<float> in) {
        const auto out = ai.runTensors(model(f), {{QString(), in.data(), {1, (long long)in.size()}}}, &err);
        return out.value(QStringLiteral("output"));
    };
    std::vector<QImage> faces; // the made faces (512 x 512)
    faces.reserve(size_t(made));
    for (int i = 0; i < made; ++i) {
        if (cancel && cancel->load()) {
            r.cancelled = true;
            return r; // the writer removes the unfinished file
        }
        const Pose& pose = poses[i];
        std::array<float, 63> xd = transform(k, k.pitch + pose.pitch, k.yaw + pose.yaw, k.roll + pose.roll);
        auto addDelta = [&](const std::vector<float>& d) {
            for (size_t j = 0; j < 63 && j < d.size(); ++j)
                xd[j] += d[j];
        };
        if (pose.eye >= 0) {
            std::vector<float> in(xs.begin(), xs.end());
            in.insert(in.end(), {float(eyes[0]), float(eyes[1]), float(pose.eye)});
            addDelta(runSmall("stitching_eye.onnx", in));
        }
        if (pose.mouth >= 0) {
            std::vector<float> in(xs.begin(), xs.end());
            in.insert(in.end(), {float(mouth), float(pose.mouth)});
            addDelta(runSmall("stitching_lip.onnx", in));
        }
        {   // Stitching: the face fits back into the picture.
            std::vector<float> in(xs.begin(), xs.end());
            in.insert(in.end(), xd.begin(), xd.end());
            const std::vector<float> d = runSmall("stitching.onnx", in);
            if (d.size() < 65) {
                r.error = err;
                return r;
            }
            addDelta(d);
            for (int n = 0; n < 21; ++n)
                xd[size_t(n) * 3] += d[63], xd[size_t(n) * 3 + 1] += d[64];
        }
        const QVector<long long> kpShape{1, 21, 3};
        const auto w = ai.runTensors(model("warping_spade.onnx"),
                                     {{QStringLiteral("feature_3d"), fs.data(), {1, 32, 16, 64, 64}},
                                      {QStringLiteral("kp_driving"), xd.data(), kpShape},
                                      {QStringLiteral("kp_source"), xs.data(), kpShape}},
                                     &err);
        QImage face512 = fromTensor(w.value(QStringLiteral("out")), 512, 512);
        if (face512.isNull()) {
            r.error = err.isEmpty() ? QObject::tr("The LivePortrait model did not answer as expected.") : err;
            return r;
        }
        faces.push_back(face512.convertToFormat(QImage::Format_RGB888)); // (a quarter less memory)
        ++r.frames;
        if (progress)
            progress(4 + int(90.0 * (i + 1) / made));
    }

    // 6. The video: each frame's face (made, or two made ones mixed) back
    //    into the picture (soft edges), as the camera sees it.
    auto place = [&](const QImage& face512) {
        QImage placed(size, QImage::Format_RGB32);
        placed.fill(Qt::black);
        {
            QPainter p(&placed);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.setTransform(fromCrop);
            p.drawImage(0, 0, face512);
        }
        QImage frame = src.copy();
        for (int y = 0; y < size.height(); ++y) {
            QRgb* f = reinterpret_cast<QRgb*>(frame.scanLine(y));
            const QRgb* a = reinterpret_cast<const QRgb*>(placed.constScanLine(y));
            const float* m = mask.data() + size_t(y) * size.width();
            for (int x = 0; x < size.width(); ++x)
                if (m[x] > 0) {
                    const float u = m[x];
                    f[x] = qRgb(int(qRed(a[x]) * u + qRed(f[x]) * (1 - u) + 0.5f), int(qGreen(a[x]) * u + qGreen(f[x]) * (1 - u) + 0.5f),
                                int(qBlue(a[x]) * u + qBlue(f[x]) * (1 - u) + 0.5f));
                }
        }
        return frame;
    };
    for (int j = 0; j < total; ++j) {
        if (cancel && cancel->load()) {
            r.cancelled = true;
            return r;
        }
        const double t = j / outFps;
        const double at = std::fmod(t, loopLength) * madeFps; // in made frames (the loop closes: last -> first)
        const int a = std::min(made - 1, int(at));
        const double f = at - a;
        const QImage& fa = faces[size_t(a)];
        const QImage& fb = faces[size_t((a + 1) % made)];
        const QImage face = f < 0.02 ? fa : f > 0.98 ? fb : mix(fa, fb, f);
        if (!writer.write(seen(place(face), t), &err)) {
            r.error = err;
            return r;
        }
        if (progress)
            progress(94 + int(5.0 * (j + 1) / total));
    }
    if (!writer.finish(&err)) {
        r.error = err;
        return r;
    }
    r.ok = true;
    return r;
}

} // namespace mf
