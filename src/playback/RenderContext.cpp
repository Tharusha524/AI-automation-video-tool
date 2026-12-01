#include "RenderContext.h"

#include "Project.h"

#include <QFileInfo>

#include <atomic>

namespace mf {

RenderContextPtr buildRenderContext(const Project& project,
                                    const std::function<QString(const MediaItem&)>& proxyPathFor, bool useProxies)
{
    static std::atomic<quint64> revisions{0};
    auto ctx = std::make_shared<RenderContext>();
    ctx->timeline = project.timeline()->snapshot();
    ctx->canvas = QSize(project.settings().width, project.settings().height);
    ctx->fps = project.settings().frameRate;
    ctx->useProxies = useProxies;
    ctx->revision = ++revisions;
    for (const MediaItem& m : project.media()) {
        MediaRef r;
        r.id = m.id;
        r.path = m.path;
        r.type = m.type;
        r.missing = m.missing;
        r.width = m.info.width;
        r.height = m.info.height;
        if (proxyPathFor) {
            const QString proxy = proxyPathFor(m);
            if (!proxy.isEmpty() && QFileInfo::exists(proxy))
                r.proxyPath = proxy;
        }
        ctx->media.insert(m.id, r);
    }
    return ctx;
}

} // namespace mf
