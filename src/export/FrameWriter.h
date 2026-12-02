#pragma once
// Writes a video file from QImage frames (for generated footage such as
// AI background removal). ProRes 4444 in .mov keeps transparency.

#include "Flicks.h"

#include <QImage>
#include <QString>

#include <memory>

namespace mf {

class FrameWriter {
public:
    FrameWriter();
    ~FrameWriter();
    FrameWriter(const FrameWriter&) = delete;
    FrameWriter& operator=(const FrameWriter&) = delete;

    // alpha = ProRes 4444 with transparency (.mov); otherwise ProRes 422 HQ.
    bool open(const QString& path, QSize size, Rational fps, bool alpha, QString* error);
    // Frames in order; scaled to the size given to open() when they differ.
    bool write(const QImage& frame, QString* error);
    // Finishes the file. Without finish() (or after a failure) the file is removed.
    bool finish(QString* error);
    int framesWritten() const;

private:
    struct Impl;
    std::unique_ptr<Impl> d;
};

} // namespace mf
