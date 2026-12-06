#include "CorePlatformBackend.h"

#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QString>
#include <QTransform>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#ifdef JANUS_HAS_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/display.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#elif defined(JANUS_HAS_QT_MULTIMEDIA)
#include <QCoreApplication>
#include <QEventLoop>
#include <QMediaMetaData>
#include <QMediaPlayer>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>
#endif

namespace janus::core::platform {
namespace {

janus::spi::PixelBuffer pixelBufferFromRgbaImage(const QImage& img) {
    janus::spi::PixelBuffer out;
    if (img.isNull()) return out;
    QImage rgba = (img.format() == QImage::Format_RGBA8888)
        ? img
        : img.convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull() || rgba.width() <= 0 || rgba.height() <= 0) return out;
    out.width = uint32_t(rgba.width());
    out.height = uint32_t(rgba.height());
    out.strideBytes = uint32_t(rgba.width()) * 4u;
    out.format = janus::spi::PixelFormat::Rgba8888;
    out.bytes.resize(size_t(out.strideBytes) * size_t(out.height));
    for (uint32_t y = 0; y < out.height; ++y) {
        uint8_t* dst = out.bytes.data() + size_t(y) * out.strideBytes;
        std::memcpy(dst, rgba.constScanLine(int(y)), out.strideBytes);
        for (uint32_t x = 0; x < out.width; ++x) {
            dst[size_t(x) * 4u + 3u] = 255u;
        }
    }
    return out;
}

#ifdef JANUS_HAS_FFMPEG

struct AvFormatCloser {
    void operator()(AVFormatContext* ctx) const noexcept {
        if (ctx) avformat_close_input(&ctx);
    }
};
struct AvCodecCloser {
    void operator()(AVCodecContext* ctx) const noexcept {
        if (ctx) avcodec_free_context(&ctx);
    }
};
struct AvFrameCloser {
    void operator()(AVFrame* f) const noexcept {
        if (f) av_frame_free(&f);
    }
};
struct AvPacketCloser {
    void operator()(AVPacket* p) const noexcept {
        if (p) av_packet_free(&p);
    }
};
struct SwsCloser {
    void operator()(SwsContext* s) const noexcept {
        if (s) sws_freeContext(s);
    }
};

int32_t extractRotationDeg(const AVStream* stream) {
    if (!stream) return 0;
#if LIBAVCODEC_VERSION_MAJOR >= 60
    if (stream->codecpar && stream->codecpar->nb_coded_side_data > 0) {
        const AVPacketSideData* sd = av_packet_side_data_get(
            stream->codecpar->coded_side_data,
            stream->codecpar->nb_coded_side_data,
            AV_PKT_DATA_DISPLAYMATRIX);
        if (sd && sd->size >= 9 * int(sizeof(int32_t))) {
            const double rot = -av_display_rotation_get(reinterpret_cast<const int32_t*>(sd->data));
            if (std::isfinite(rot)) {
                int32_t deg = static_cast<int32_t>(std::llround(rot));
                return ((deg % 360) + 360) % 360;
            }
        }
    }
#endif
    if (AVDictionaryEntry* tag = av_dict_get(stream->metadata, "rotate", nullptr, 0)) {
        if (tag->value) {
            int32_t deg = QString::fromUtf8(tag->value).toInt();
            return ((deg % 360) + 360) % 360;
        }
    }
    return 0;
}

bool decodeSingleFrame(AVFormatContext* fmt,
                       AVCodecContext* dec,
                       int streamIdx,
                       AVFrame* frame,
                       AVPacket* pkt) {
    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == streamIdx) {
            if (avcodec_send_packet(dec, pkt) >= 0) {
                const int rx = avcodec_receive_frame(dec, frame);
                if (rx == 0) {
                    av_packet_unref(pkt);
                    return true;
                }
            }
        }
        av_packet_unref(pkt);
    }
    avcodec_send_packet(dec, nullptr);
    return avcodec_receive_frame(dec, frame) == 0;
}

janus::spi::VideoProbeResult probeWithFfmpeg(const QString& absPath, int extent) {
    janus::spi::VideoProbeResult out;
    const QByteArray nativePath = QFile::encodeName(absPath);

    AVFormatContext* rawFmt = nullptr;
    if (avformat_open_input(&rawFmt, nativePath.constData(), nullptr, nullptr) < 0 || !rawFmt) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }
    std::unique_ptr<AVFormatContext, AvFormatCloser> fmt(rawFmt);

    if (avformat_find_stream_info(fmt.get(), nullptr) < 0) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }

    const AVCodec* decoder = nullptr;
    const int streamIdx = av_find_best_stream(fmt.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (streamIdx < 0 || !decoder) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }

    AVStream* stream = fmt->streams[streamIdx];
    std::unique_ptr<AVCodecContext, AvCodecCloser> dec(avcodec_alloc_context3(decoder));
    if (!dec || avcodec_parameters_to_context(dec.get(), stream->codecpar) < 0) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }
    if (avcodec_open2(dec.get(), decoder, nullptr) < 0) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }

    if (fmt->duration != AV_NOPTS_VALUE && fmt->duration >= 0) {
        out.durationMs = int64_t((fmt->duration * 1000LL) / AV_TIME_BASE);
    } else if (stream->duration != AV_NOPTS_VALUE && stream->duration >= 0 && stream->time_base.den > 0) {
        out.durationMs = int64_t(std::llround(double(stream->duration) * av_q2d(stream->time_base) * 1000.0));
    }

    const int32_t rawW = dec->width;
    const int32_t rawH = dec->height;
    out.orientationDeg = extractRotationDeg(stream);
    const bool swapped = (out.orientationDeg == 90 || out.orientationDeg == 270);
    out.width = swapped ? rawH : rawW;
    out.height = swapped ? rawW : rawH;

    if (stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0) {
        out.frameRate = av_q2d(stream->avg_frame_rate);
    } else if (stream->r_frame_rate.num > 0 && stream->r_frame_rate.den > 0) {
        out.frameRate = av_q2d(stream->r_frame_rate);
    }
    if (stream->codecpar && stream->codecpar->bit_rate > 0) {
        out.bitrateBps = stream->codecpar->bit_rate;
    } else if (fmt->bit_rate > 0) {
        out.bitrateBps = fmt->bit_rate;
    }
    out.metadataValid = (out.width > 0 && out.height > 0) || out.durationMs >= 0;

    std::unique_ptr<AVFrame, AvFrameCloser> frame(av_frame_alloc());
    std::unique_ptr<AVPacket, AvPacketCloser> pkt(av_packet_alloc());
    if (!frame || !pkt) {
        out.errorCode = -7;
        return out;
    }

    bool gotFrame = false;
    if (out.durationMs > 200) {
        const double targetSec = std::min(1.0, (double(out.durationMs) / 1000.0) * 0.1);
        const int64_t ts = int64_t(targetSec * AV_TIME_BASE);
        if (av_seek_frame(fmt.get(), -1, ts, AVSEEK_FLAG_BACKWARD) >= 0) {
            avcodec_flush_buffers(dec.get());
            gotFrame = decodeSingleFrame(fmt.get(), dec.get(), streamIdx, frame.get(), pkt.get());
        }
    }
    if (!gotFrame) {
        av_seek_frame(fmt.get(), -1, 0, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(dec.get());
        gotFrame = decodeSingleFrame(fmt.get(), dec.get(), streamIdx, frame.get(), pkt.get());
    }
    if (!gotFrame || frame->width <= 0 || frame->height <= 0) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }

    int dstW = frame->width;
    int dstH = frame->height;
    if (dstW > extent || dstH > extent) {
        const double scale = std::min(double(extent) / double(dstW), double(extent) / double(dstH));
        dstW = std::max(1, int(std::llround(dstW * scale)));
        dstH = std::max(1, int(std::llround(dstH * scale)));
    }

    std::unique_ptr<SwsContext, SwsCloser> sws(sws_getContext(
        frame->width, frame->height, static_cast<AVPixelFormat>(frame->format),
        dstW, dstH, AV_PIX_FMT_RGBA,
        SWS_BILINEAR, nullptr, nullptr, nullptr));
    if (!sws) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }

    QImage img(dstW, dstH, QImage::Format_RGBA8888);
    if (img.isNull()) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }
    uint8_t* dstData[4] = {img.bits(), nullptr, nullptr, nullptr};
    int dstLinesize[4] = {int(img.bytesPerLine()), 0, 0, 0};
    sws_scale(sws.get(), frame->data, frame->linesize, 0, frame->height, dstData, dstLinesize);

    if (out.orientationDeg != 0) {
        QTransform xf;
        xf.rotate(out.orientationDeg);
        img = img.transformed(xf, Qt::SmoothTransformation);
    }

    out.frame = pixelBufferFromRgbaImage(img);
    out.errorCode = out.frame.empty() ? static_cast<int32_t>(0x8004B200u) : 0;
    return out;
}

#elif defined(JANUS_HAS_QT_MULTIMEDIA)

janus::spi::VideoProbeResult probeWithQtMultimedia(const QString& absPath, int extent) {
    janus::spi::VideoProbeResult out;
    if (!QCoreApplication::instance()) {
        out.errorCode = -2;
        return out;
    }
    QMediaPlayer player;
    QVideoSink sink;
    player.setVideoSink(&sink);

    QImage captured;
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(2500);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);

    QObject::connect(&sink, &QVideoSink::videoFrameChanged, &loop, [&](const QVideoFrame& vf) {
        if (!vf.isValid() || !captured.isNull()) return;
        const QImage img = vf.toImage();
        if (!img.isNull()) {
            captured = img;
            loop.quit();
        }
    });
    QObject::connect(&player, &QMediaPlayer::errorOccurred, &loop,
                     [&](QMediaPlayer::Error, const QString&) {
        out.errorCode = static_cast<int32_t>(0x8004B200u);
        loop.quit();
    });

    player.setSource(QUrl::fromLocalFile(absPath));
    player.play();
    timer.start();
    loop.exec();
    player.stop();

    if (player.duration() > 0) {
        out.durationMs = player.duration();
    }
    const QSize res = player.metaData().value(QMediaMetaData::Resolution).toSize();
    if (res.isValid() && !res.isEmpty()) {
        out.width = res.width();
        out.height = res.height();
    } else if (!captured.isNull()) {
        out.width = captured.width();
        out.height = captured.height();
    }
    out.metadataValid = (out.width > 0 && out.height > 0) || out.durationMs >= 0;
    if (captured.isNull()) {
        if (out.errorCode == 0) out.errorCode = static_cast<int32_t>(0x8004B200u);
        return out;
    }
    if (captured.width() > extent || captured.height() > extent) {
        captured = captured.scaled(extent, extent, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    out.frame = pixelBufferFromRgbaImage(captured);
    out.errorCode = out.frame.empty() ? static_cast<int32_t>(0x8004B200u) : 0;
    return out;
}

#endif

class LinuxVideoThumbnailProvider final : public janus::spi::IVideoThumbnailProvider {
public:
    janus::spi::VideoProbeResult probeVideo(std::string_view filePath, int targetEdgePx) override {
        janus::spi::VideoProbeResult out;
        const QString qpath = QString::fromUtf8(filePath.data(), qsizetype(filePath.size()));
        if (qpath.isEmpty()) {
            out.errorCode = -1;
            return out;
        }
        const QFileInfo fi(qpath);
        if (!fi.exists() || !fi.isFile()) {
            out.errorCode = -1;
            return out;
        }
        const int extent = std::clamp(targetEdgePx > 0 ? targetEdgePx : 256, 32, 1024);
        const QString absPath = fi.absoluteFilePath();

#ifdef JANUS_HAS_FFMPEG
        return probeWithFfmpeg(absPath, extent);
#elif defined(JANUS_HAS_QT_MULTIMEDIA)
        return probeWithQtMultimedia(absPath, extent);
#else
        Q_UNUSED(absPath);
        Q_UNUSED(extent);
        out.errorCode = -1;
        return out;
#endif
    }
};

}  // namespace

std::shared_ptr<janus::spi::IVideoThumbnailProvider> createDefaultVideoThumbnailProvider() {
    return std::make_shared<LinuxVideoThumbnailProvider>();
}

}  // namespace janus::core::platform
