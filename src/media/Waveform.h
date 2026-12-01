#pragma once
// Audio waveform peaks for timeline drawing. Computed once per media file in
// the background and cached on disk (<Cache>/waveforms).

#include "MediaItem.h"

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QSet>

#include <atomic>
#include <memory>
#include <vector>

class QThreadPool;

namespace mf {

struct WaveformData {
    static constexpr int kPeaksPerSecond = 200; // one min/max pair per 5 ms
    std::vector<float> peaks; // interleaved min,max (mono mix), range -1..1
    int count() const { return int(peaks.size() / 2); }
};

// Decodes the whole audio stream. Returns nullptr on failure.
std::shared_ptr<WaveformData> computeWaveform(const QString& path, const std::atomic<bool>* cancel = nullptr);
bool saveWaveform(const WaveformData& w, const QString& file);
std::shared_ptr<WaveformData> loadWaveform(const QString& file);

class WaveformCache : public QObject {
    Q_OBJECT
public:
    explicit WaveformCache(const QString& cacheDir, QObject* parent = nullptr);
    ~WaveformCache() override;

    QString filePathFor(const MediaItem& item) const;
    // Returns the waveform if available; otherwise starts computing it and
    // emits ready() later.
    std::shared_ptr<const WaveformData> get(const MediaItem& item);

signals:
    void ready(const QString& mediaId);

private:
    QString m_dir;
    QMutex m_mutex;
    QHash<QString, std::shared_ptr<const WaveformData>> m_memory; // key -> data
    QSet<QString> m_pending;
    QThreadPool* m_pool;
    std::atomic<bool> m_cancel{false};
};

} // namespace mf
