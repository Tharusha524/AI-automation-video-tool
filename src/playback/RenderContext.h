#pragma once
// Everything a background thread needs to render or mix the timeline,
// copied from the project (immutable, shared between threads).

#include "MediaItem.h"
#include "Timeline.h"

#include <QHash>
#include <QSize>

#include <functional>
#include <memory>

namespace mf {

struct MediaRef {
    QString id;
    QString path;
    QString proxyPath; // empty = no proxy available
    MediaType type = MediaType::Unknown;
    bool missing = false;
    int width = 0;  // native display size (0 for audio)
    int height = 0;
};

struct RenderContext {
    TimelineSnapshot timeline;
    QHash<QString, MediaRef> media;
    QSize canvas{1920, 1080};
    Rational fps{30, 1};
    bool useProxies = true;
    int motionBlurSamples = 4; // per frame, for layers with motion blur (export uses more)
    quint64 revision = 0; // changes whenever anything above changes
};

using RenderContextPtr = std::shared_ptr<const RenderContext>;

class Project;

// Snapshot of the project for rendering. proxyPathFor returns the proxy file
// for a media item ("" if none).
RenderContextPtr buildRenderContext(const Project& project,
                                    const std::function<QString(const MediaItem&)>& proxyPathFor,
                                    bool useProxies);

// Clip on `track` that covers time t, or nullptr.
const Clip* clipAt(const Track& track, Flicks t);

} // namespace mf
