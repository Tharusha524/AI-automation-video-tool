#include "MediaProbe.h"

#include "FFmpegUtil.h"

#include <QFileInfo>
#include <QImageReader>
#include <QSvgRenderer>

namespace mf {

namespace ff {
FormatPtr openInput(const QString& path, QString* error)
{
    AVFormatContext* raw = nullptr;
    const QByteArray utf8 = path.toUtf8();
    int err = avformat_open_input(&raw, utf8.constData(), nullptr, nullptr);
    if (err < 0) {
        if (error)
            *error = QStringLiteral("Cannot open file: %1").arg(errorString(err));
        return {};
    }
    FormatPtr fmt(raw);
    err = avformat_find_stream_info(fmt.get(), nullptr);
    if (err < 0) {
        if (error)
            *error = QStringLiteral("Cannot read stream info: %1").arg(errorString(err));
        return {};
    }
    return fmt;
}
} // namespace ff

namespace {

ProbeResult probeVector(const QString& path)
{
    ProbeResult r;
    QSvgRenderer svg(path);
    if (!svg.isValid()) {
        r.error = QStringLiteral("Invalid or unsupported SVG file.");
        return r;
    }
    QSize size = svg.defaultSize();
    if (size.isEmpty())
        size = svg.viewBox().size();
    r.ok = true;
    r.type = MediaType::Vector;
    r.info.width = size.width();
    r.info.height = size.height();
    r.info.hasVideo = true;
    r.info.videoCodec = QStringLiteral("svg");
    return r;
}

bool probeImageWithQt(const QString& path, ProbeResult& r)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    if (!reader.canRead())
        return false;
    QSize size = reader.size();
    if (!size.isValid()) {
        const QImage img = reader.read();
        if (img.isNull())
            return false;
        size = img.size();
    } else if (reader.transformation() & QImageIOHandler::TransformationRotate90) {
        size.transpose(); // EXIF rotation swaps width/height
    }
    r.ok = true;
    r.type = MediaType::Image;
    r.info.width = size.width();
    r.info.height = size.height();
    r.info.hasVideo = true;
    r.info.videoCodec = QString::fromLatin1(reader.format());
    return true;
}

bool isStillImageContainer(const AVFormatContext* fmt)
{
    const QString name = QString::fromLatin1(fmt->iformat->name);
    return name.startsWith(QLatin1String("image2")) || name.endsWith(QLatin1String("_pipe"));
}

} // namespace

ProbeResult probeMedia(const QString& path)
{
    ProbeResult r;
    const QFileInfo fi(path);
    if (!fi.exists() || !fi.isFile()) {
        r.error = QStringLiteral("File not found.");
        return r;
    }
    const MediaType byExt = mediaTypeFromExtension(fi.suffix());
    if (byExt == MediaType::Vector)
        return probeVector(path);
    if (byExt == MediaType::Image && probeImageWithQt(path, r))
        return r;

    QString err;
    ff::FormatPtr fmt = ff::openInput(path, &err);
    if (!fmt) {
        r.error = err;
        return r;
    }

    MediaInfo& info = r.info;
    // FFmpeg demuxer names can be lists ("mov,mp4,m4a,..."); show the file's
    // own extension in that case, which is what users recognise.
    info.container = QString::fromLatin1(fmt->iformat->name);
    if (info.container.contains(QLatin1Char(',')) && !fi.suffix().isEmpty())
        info.container = fi.suffix().toUpper();
    info.bitRate = fmt->bit_rate;
    if (fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0)
        info.duration = time::fromTimeBase(fmt->duration, 1, AV_TIME_BASE);

    const int vIdx = av_find_best_stream(fmt.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vIdx >= 0) {
        const AVStream* st = fmt->streams[vIdx];
        // Album art inside an audio file is not a video track.
        if (!(st->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            const AVCodecParameters* par = st->codecpar;
            info.hasVideo = true;
            info.width = par->width;
            info.height = par->height;
            info.videoCodec = QString::fromLatin1(avcodec_get_name(par->codec_id));
            if (const char* pf = av_get_pix_fmt_name(AVPixelFormat(par->format)))
                info.pixelFormat = QString::fromLatin1(pf);
            AVRational fr = st->avg_frame_rate;
            if (fr.num <= 0 || fr.den <= 0)
                fr = st->r_frame_rate;
            if (fr.num > 0 && fr.den > 0)
                info.frameRate = time::normalizeFps(av_q2d(fr));
            if (info.duration <= 0 && st->duration != AV_NOPTS_VALUE)
                info.duration = time::fromTimeBase(st->duration, st->time_base.num, st->time_base.den);
            // Display aspect: apply non-square pixels.
            if (par->sample_aspect_ratio.num > 0 && par->sample_aspect_ratio.den > 0 &&
                par->sample_aspect_ratio.num != par->sample_aspect_ratio.den) {
                info.width = int(std::lround(double(info.width) * par->sample_aspect_ratio.num /
                                             par->sample_aspect_ratio.den));
            }
        }
    }

    const int aIdx = av_find_best_stream(fmt.get(), AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (aIdx >= 0) {
        const AVCodecParameters* par = fmt->streams[aIdx]->codecpar;
        info.hasAudio = true;
        info.sampleRate = par->sample_rate;
        info.channels = par->ch_layout.nb_channels;
        info.audioCodec = QString::fromLatin1(avcodec_get_name(par->codec_id));
    }

    if (info.hasVideo) {
        r.type = (byExt == MediaType::Image || isStillImageContainer(fmt.get())) ? MediaType::Image : MediaType::Video;
        if (r.type == MediaType::Image) {
            info.duration = 0;
            info.frameRate = {};
        }
    } else if (info.hasAudio) {
        r.type = MediaType::Audio;
    } else {
        r.error = QStringLiteral("No video or audio found in this file.");
        return r;
    }
    r.ok = true;
    return r;
}

} // namespace mf
