#pragma once
// Frame-accurate video decoder (software, FFmpeg).
//
// frameAt(t) returns the frame that is on screen at source time t: the last
// frame whose timestamp is <= t. Sequential requests (playback) decode
// forward without seeking; jumps seek to the previous keyframe and decode up
// to the target. Not thread-safe: one decoder per thread.
//
// Measured on the target PC: software decoding of 1080p H.264 runs at ~540
// fps with 4 threads while D3D11VA hardware decoding managed ~66 fps (driver
// 30.0.101.2079), so hardware decoding is not used (see docs).

#include "Flicks.h"

#include <QImage>
#include <QSize>
#include <QString>

#include <memory>

namespace mf {

class VideoDecoder {
public:
    VideoDecoder();
    ~VideoDecoder();
    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;

    bool open(const QString& path, int threads = 2, QString* error = nullptr);
    void close();
    bool isOpen() const;
    QString path() const { return m_path; }

    // Frame shown at source time t, scaled to fit maxSize (display aspect kept).
    QImage frameAt(Flicks t, QSize maxSize, Flicks* framePts = nullptr);

    // Decode keyframes only (much faster; frameAt then returns the last
    // keyframe at or before t). Set right after open().
    void setKeyframesOnly(bool on);

    Rational frameRate() const;
    Flicks duration() const;
    QSize displaySize() const;

    // Statistics for tests / profiling.
    int seekCount() const { return m_seeks; }
    int decodedFrames() const { return m_decoded; }

private:
    struct Impl;
    std::unique_ptr<Impl> d;
    QString m_path;
    int m_seeks = 0;
    int m_decoded = 0;
};

} // namespace mf
