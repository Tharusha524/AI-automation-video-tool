#include "FrameWriter.h"

#include "CodecSession.h"

#include <QDir>
#include <QFile>

namespace mf {

struct FrameWriter::Impl {
    struct OutputDeleter {
        void operator()(AVFormatContext* c) const
        {
            if (!c)
                return;
            if (c->pb && !(c->oformat->flags & AVFMT_NOFILE))
                avio_closep(&c->pb);
            avformat_free_context(c);
        }
    };
    std::unique_ptr<AVFormatContext, OutputDeleter> oc;
    exp::VideoEncoder enc;
    AVStream* stream = nullptr;
    QString path;
    QSize size;
    bool alpha = false;
    int64_t pts = 0;
    QString writeError;

    void abandon()
    {
        oc.reset();
        if (!path.isEmpty())
            QFile::remove(path);
        path.clear();
    }
};

FrameWriter::FrameWriter() : d(std::make_unique<Impl>()) {}

FrameWriter::~FrameWriter()
{
    if (d->oc)
        d->abandon(); // not finished: no half-written file stays behind
}

int FrameWriter::framesWritten() const { return int(d->pts); }

bool FrameWriter::open(const QString& path, QSize size, Rational fps, bool alpha, QString* error)
{
    auto fail = [&](const QString& e) {
        if (error) *error = e;
        d->abandon();
        return false;
    };
    // ProRes needs even dimensions.
    size = QSize(std::max(2, size.width() & ~1), std::max(2, size.height() & ~1));
    d->path = path;
    d->size = size;
    d->alpha = alpha;
    d->pts = 0;
    QFile::remove(path);
    AVFormatContext* raw = nullptr;
    if (avformat_alloc_output_context2(&raw, nullptr, "mov", path.toUtf8().constData()) < 0 || !raw)
        return fail(QStringLiteral("Cannot create a .mov file."));
    d->oc.reset(raw);
    exp::VideoParams vp;
    vp.size = size;
    vp.fps = fps.isValid() ? fps : Rational{30, 1};
    vp.alpha = alpha;
    QString err;
    if (!d->enc.open(QStringLiteral("prores_ks"), vp, raw->oformat->flags & AVFMT_GLOBALHEADER, &err))
        return fail(err);
    d->stream = avformat_new_stream(raw, nullptr);
    avcodec_parameters_from_context(d->stream->codecpar, d->enc.context());
    d->stream->time_base = d->enc.context()->time_base;
    d->stream->avg_frame_rate = d->enc.context()->framerate;
    int rc = avio_open(&raw->pb, path.toUtf8().constData(), AVIO_FLAG_WRITE);
    if (rc < 0)
        return fail(QStringLiteral("Cannot create %1: %2").arg(QDir::toNativeSeparators(path), ff::errorString(rc)));
    rc = avformat_write_header(raw, nullptr);
    if (rc < 0)
        return fail(QStringLiteral("Cannot write the file header: %1").arg(ff::errorString(rc)));
    return true;
}

bool FrameWriter::write(const QImage& frame, QString* error)
{
    if (!d->oc) {
        if (error) *error = QStringLiteral("The file is not open.");
        return false;
    }
    QImage img = frame.size() == d->size ? frame : frame.scaled(d->size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(d->alpha ? QImage::Format_ARGB32 : QImage::Format_ARGB32_Premultiplied);
    AVFormatContext* oc = d->oc.get();
    const exp::PacketSink sink = [&](AVPacket* p) {
        av_packet_rescale_ts(p, d->enc.context()->time_base, d->stream->time_base);
        p->stream_index = d->stream->index;
        const int w = av_interleaved_write_frame(oc, p);
        if (w < 0 && d->writeError.isEmpty())
            d->writeError = w == AVERROR(ENOSPC) ? QStringLiteral("The disk is full.")
                                                 : QStringLiteral("Could not write the file: %1").arg(ff::errorString(w));
        return w >= 0;
    };
    QString err;
    if (!d->enc.encode(img, d->pts++, sink, &err) || !d->writeError.isEmpty()) {
        if (error) *error = d->writeError.isEmpty() ? err : d->writeError;
        d->abandon();
        return false;
    }
    return true;
}

bool FrameWriter::finish(QString* error)
{
    if (!d->oc) {
        if (error) *error = QStringLiteral("The file is not open.");
        return false;
    }
    AVFormatContext* oc = d->oc.get();
    const exp::PacketSink sink = [&](AVPacket* p) {
        av_packet_rescale_ts(p, d->enc.context()->time_base, d->stream->time_base);
        p->stream_index = d->stream->index;
        return av_interleaved_write_frame(oc, p) >= 0;
    };
    QString err;
    const bool flushed = d->enc.flush(sink, &err);
    const int rc = flushed ? av_write_trailer(oc) : -1;
    if (!flushed || rc < 0 || d->pts == 0) {
        if (error) *error = !err.isEmpty() ? err : d->pts == 0 ? QStringLiteral("No frames were written.")
                                                               : QStringLiteral("Could not finish the file.");
        d->abandon();
        return false;
    }
    d->oc.reset();
    d->path.clear();
    return true;
}

} // namespace mf
