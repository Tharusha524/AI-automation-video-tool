#pragma once
// "Animate this picture": the math around LivePortrait (MIT, KwaiVGI),
// rebuilt from its Python code. The face is found by YuNet (5 points) and
// LivePortrait's own landmark model (203 points); the head pose, blinks and
// mouth are then moved through 21 implicit 3D keypoints. Pure functions;
// PortraitAnimator runs the models.

#include <QPointF>
#include <QTransform>
#include <QVector>

#include <array>

namespace mf::portrait {

// The square crop around a face (LivePortrait crop.py): from 5 points
// (YuNet) or 203 points (the landmark model). Rotated so the eyes are level.
struct FaceCrop {
    QPointF center;
    double size = 0;   // side, source pixels
    double angle = 0;  // radians
    // Source picture -> crop of `dsize` pixels (and back with inverted()).
    QTransform toCrop(int dsize) const;
};
FaceCrop cropFromLandmarks(const QVector<QPointF>& pts, double scale, double vx = 0, double vy = -0.1);

// Head angle in degrees from the model's 66 bins (softmax, 3 degrees each).
double headDegrees(const float* bins66);

using Mat3 = std::array<double, 9>; // row-major
// LivePortrait's rotation (pitch, yaw, roll in degrees), already transposed
// as its keypoints are multiplied from the left: kp @ R.
Mat3 rotation(double pitch, double yaw, double roll);

// What the motion model says about the face.
struct Keypoints {
    double pitch = 0, yaw = 0, roll = 0; // degrees
    std::array<float, 3> t{};
    std::array<float, 63> exp{};
    float scale = 1;
    std::array<float, 63> kp{};
};
// The 21 keypoints in a pose: (kp @ R + exp) * scale + (tx, ty, 0).
std::array<float, 63> transform(const Keypoints& k, double pitch, double yaw, double roll);

// How open the eyes (left, right) and the mouth are, from the 203 landmarks.
std::array<double, 2> eyeOpen(const QVector<QPointF>& lmk203);
double mouthOpen(const QVector<QPointF>& lmk203);

// One frame of the animation.
struct Pose {
    double pitch = 0, yaw = 0, roll = 0; // degrees, added to the picture's own pose
    double eye = -1;   // eye openness to show (-1 = as in the picture)
    double mouth = -1; // mouth openness to show (-1 = as in the picture)
};
enum class Liveliness { Gentle, Lively };
// A loop of `frames` poses: the head sways (it ends where it started, so the
// clip can repeat), the eyes blink every few seconds, and when `loudness`
// (0..1 per frame, e.g. a voice) is given the mouth moves with it.
// eyesOpen: the picture's own eye openness (blinks close from there).
QVector<Pose> motion(int frames, double fps, Liveliness how, double eyesOpen, const QVector<double>& loudness = {},
                     unsigned seed = 1);

} // namespace mf::portrait
