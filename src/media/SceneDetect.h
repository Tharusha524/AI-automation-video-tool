#pragma once
// Classic (non-AI) analysis used by the AI tools menu:
// - scene cut detection in video (colour-histogram change between frames);
// - audio as 16 kHz mono float (what Whisper expects).

#include "Flicks.h"

#include <QString>
#include <QVector>

#include <atomic>
#include <functional>
#include <vector>

namespace mf {

// Times (source time, inside [start, start + duration)) where the picture
// cuts to a different shot. Shots shorter than minShot are merged.
QVector<Flicks> detectSceneCuts(const QString& videoPath, Flicks start, Flicks duration,
                                const std::atomic<bool>* cancel = nullptr,
                                const std::function<void(double)>& progress = {}, double minShotSeconds = 0.5);

// [start, start + duration) of a media file as 16 kHz mono float.
std::vector<float> extractSpeechAudio(const QString& path, Flicks start, Flicks duration,
                                      const std::atomic<bool>* cancel = nullptr);
// 48 kHz stereo interleaved -> 16 kHz mono (low-pass + decimate by 3).
std::vector<float> to16kMono(const float* interleaved48k, std::int64_t frames);

} // namespace mf
