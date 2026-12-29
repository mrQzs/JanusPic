#include "RawImageSource.h"

#include "CodecFileAdapters.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"
#include "janus/core/ImageAttributes.h"

#include <libraw/libraw.h>

#include <QFileInfo>
#include <QImage>

#include <algorithm>
#include <memory>

namespace janus::core {

namespace {

class RawImageStream final : public IImageStream {
public:
    explicit RawImageStream(QImage image) : m_image(std::move(image)) {}

    QSize  size() const noexcept override { return m_image.size(); }
    int    frameCount() const noexcept override { return 1; }
    QImage readFrame(int /*index*/) override { return m_image; }

private:
    QImage m_image;
};

struct RawThumbDeleter {
    void operator()(libraw_processed_image_t* image) const noexcept {
        if (image) LibRaw::dcraw_clear_mem(image);
    }
};

using RawThumb = std::unique_ptr<libraw_processed_image_t, RawThumbDeleter>;

QString normalizedExtension(const QString& filePath) {
    return QFileInfo(filePath).suffix().toLower();
}

QImage bitmapThumbToImage(const libraw_processed_image_t& thumb) {
    if (thumb.width == 0 || thumb.height == 0 || thumb.data_size == 0) return {};

    const uchar* data = thumb.data;
    // 16c:全尺寸冲洗 output_bps=16 的 16-bit bitmap 出高位深(设计 D7)。
    // 布局假设:LibRaw dcraw_make_mem_image 为 native 序、无行距 padding 的
    // 紧凑行(dcraw 兼容约定)——仓库无 RAW fixture,该假设留真实样张人工
    // 验证(Codex 16c 审核高风险项);不匹配的 colors/bits 组合安全回退
    // 嵌入预览。width/height 为 ushort,qsizetype 乘法远离回绕(<2^33)。
    // 预览 thumb 恒 8-bit,不进 16-bit 分支。
    if (thumb.bits == 16 && (thumb.colors == 1 || thumb.colors == 3 || thumb.colors == 4)) {
        const qsizetype expected =
            qsizetype(thumb.width) * thumb.height * thumb.colors * 2;
        if (expected > qsizetype(thumb.data_size)) return {};
        const auto* src = reinterpret_cast<const quint16*>(data);
        if (thumb.colors == 1) {
            QImage image(thumb.width, thumb.height, QImage::Format_Grayscale16);
            if (image.isNull()) return {};
            for (int y = 0; y < int(thumb.height); ++y) {
                auto* dst = reinterpret_cast<quint16*>(image.scanLine(y));
                const quint16* row = src + qsizetype(y) * thumb.width;
                std::copy(row, row + thumb.width, dst);
            }
            return image;
        }
        QImage image(thumb.width, thumb.height, QImage::Format_RGBA64);
        if (image.isNull()) return {};
        const int spp = thumb.colors;
        for (int y = 0; y < int(thumb.height); ++y) {
            auto* dst = reinterpret_cast<QRgba64*>(image.scanLine(y));
            const quint16* row = src + qsizetype(y) * thumb.width * spp;
            for (int x = 0; x < int(thumb.width); ++x) {
                const quint16* px = row + qsizetype(x) * spp;
                dst[x] = qRgba64(px[0], px[1], px[2], spp == 4 ? px[3] : quint16(0xFFFF));
            }
        }
        return image;
    }
    if (thumb.colors == 1 && thumb.bits == 8) {
        const qsizetype expected = qsizetype(thumb.width) * thumb.height;
        if (expected > thumb.data_size) return {};
        return QImage(data, thumb.width, thumb.height, thumb.width, QImage::Format_Grayscale8).copy();
    }
    if (thumb.colors == 3 && thumb.bits == 8) {
        const qsizetype expected = qsizetype(thumb.width) * thumb.height * 3;
        if (expected > thumb.data_size) return {};
        return QImage(data, thumb.width, thumb.height, thumb.width * 3, QImage::Format_RGB888).copy();
    }
    if (thumb.colors == 4 && thumb.bits == 8) {
        const qsizetype expected = qsizetype(thumb.width) * thumb.height * 4;
        if (expected > thumb.data_size) return {};
        return QImage(data, thumb.width, thumb.height, thumb.width * 4, QImage::Format_RGBA8888).copy();
    }
    return {};
}

QImage thumbToImage(const libraw_processed_image_t& thumb) {
    if (thumb.type == LIBRAW_IMAGE_JPEG) {
        return QImage::fromData(thumb.data, int(thumb.data_size), "JPG");
    }
    if (thumb.type == LIBRAW_IMAGE_BITMAP) {
        return bitmapThumbToImage(thumb);
    }
    return {};
}

QImage unpackEmbeddedPreview(LibRaw& raw) {
    if (raw.unpack_thumb() != LIBRAW_SUCCESS) return {};
    int thumbStatus = LIBRAW_SUCCESS;
    RawThumb thumb(raw.dcraw_make_mem_thumb(&thumbStatus));
    if (!thumb || thumbStatus != LIBRAW_SUCCESS) return {};
    return thumbToImage(*thumb);
}

QImage developLibRaw(LibRaw& raw, bool halfSize) {
    raw.imgdata.params.half_size  = halfSize ? 1 : 0;
    raw.imgdata.params.output_bps = 16;
    raw.imgdata.params.gamm[0]    = 1.0 / 2.4;
    raw.imgdata.params.gamm[1]    = 12.92;
    if (raw.unpack() != LIBRAW_SUCCESS || raw.dcraw_process() != LIBRAW_SUCCESS)
        return {};
    int fullStatus = LIBRAW_SUCCESS;
    RawThumb full(raw.dcraw_make_mem_image(&fullStatus));
    if (!full || fullStatus != LIBRAW_SUCCESS) return {};
    return bitmapThumbToImage(*full);
}

// Lazy full-mode RAW stream: open() validates header & dimensions in <0.2 ms
// without blocking on full AHD demosaic, allowing DocumentSession to route
// viewport-fitted views through readFrameScaled (embedded preview or LibRaw
// half_size=1 2x2 super-pixel fast 16-bit decode) and 1:1 views through
// readFrame(0).
class RawLazyStream final : public IImageStream {
public:
    RawLazyStream(QString filePath,
                  std::unique_ptr<detail::RawStreamHolder> holder,
                  std::unique_ptr<LibRaw> raw,
                  QSize fullSize)
        : m_filePath(std::move(filePath)),
          m_holder(std::move(holder)),
          m_raw(std::move(raw)),
          m_size(fullSize) {}

    QSize size() const noexcept override { return m_size; }
    int   frameCount() const noexcept override { return 1; }

    QImage readFrame(int index) override {
        if (index != 0) return {};
        janus::base::HeavyWorkPermit permit;

        LibRaw* active = acquireFreshProcessor();
        if (!active) return {};

        QImage full = developLibRaw(*active, /*halfSize=*/false);
        if (!full.isNull()) return full;

        // Fallback to embedded preview if full demosaic fails on exotic/partial RAW.
        active = acquireFreshProcessor();
        return active ? unpackEmbeddedPreview(*active) : QImage{};
    }

    QImage readFrameScaled(int index, const QSize& targetSize) override {
        if (index != 0) return {};
        if (targetSize.isEmpty() ||
            (m_size.width() <= targetSize.width() && m_size.height() <= targetSize.height())) {
            return readFrame(0);
        }
        janus::base::HeavyWorkPermit permit;

        LibRaw* active = acquireFreshProcessor();
        if (!active) return {};

        // Tier 1: Unrotated embedded JPEG/Bitmap preview >= targetSize (< 10 ms).
        if (active->imgdata.sizes.flip == 0 &&
            active->imgdata.thumbnail.tlength > 0 &&
            int(active->imgdata.thumbnail.twidth) >= targetSize.width() &&
            int(active->imgdata.thumbnail.theight) >= targetSize.height()) {
            QImage thumb = unpackEmbeddedPreview(*active);
            if (!thumb.isNull() &&
                thumb.width() >= targetSize.width() &&
                thumb.height() >= targetSize.height()) {
                if (thumb.size() == targetSize) return thumb;
                return thumb.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
            active = acquireFreshProcessor();
            if (!active) return {};
        }

        // Tier 2: LibRaw half_size=1 (2x2 Bayer super-pixel merge, ~4x faster &
        // 75% less memory than full demosaic while preserving 16-bit RGBA64 & WB).
        if (qint64(targetSize.width()) * 2 <= m_size.width() &&
            qint64(targetSize.height()) * 2 <= m_size.height()) {
            QImage halfImg = developLibRaw(*active, /*halfSize=*/true);
            if (!halfImg.isNull()) {
                if (halfImg.width() <= targetSize.width() &&
                    halfImg.height() <= targetSize.height()) {
                    return halfImg;
                }
                return halfImg.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            }
        }

        // Tier 3 (FM-07 automatic fallback): full 16-bit decode + smooth scale.
        QImage full = readFrame(0);
        if (full.isNull() ||
            (full.width() <= targetSize.width() && full.height() <= targetSize.height())) {
            return full;
        }
        return full.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

private:
    LibRaw* acquireFreshProcessor() {
        if (!m_consumedInitial && m_raw) {
            m_consumedInitial = true;
            return m_raw.get();
        }
        if (!m_raw) m_raw = std::make_unique<LibRaw>();
        m_raw->recycle();
        m_holder = std::make_unique<detail::RawStreamHolder>(m_filePath);
        if (m_holder->open(*m_raw) != LIBRAW_SUCCESS) return nullptr;
        return m_raw.get();
    }

    QString m_filePath;
    std::unique_ptr<detail::RawStreamHolder> m_holder;
    std::unique_ptr<LibRaw> m_raw;
    QSize m_size;
    bool m_consumedInitial = false;
};

}  // namespace

bool RawImageSource::canHandle(const QByteArray& /*magic*/, const QString& filePath) const {
    return isRawExtension(normalizedExtension(filePath));
}

std::unique_ptr<IImageStream> RawImageSource::open(const QString& filePath) {
    if (!canHandle({}, filePath)) return nullptr;
    janus::base::HeavyWorkPermit permit;

    auto streamHolder = std::make_unique<detail::RawStreamHolder>(filePath);
    auto rawPtr = std::make_unique<LibRaw>();
    LibRaw& raw = *rawPtr;
    if (streamHolder->open(raw) != LIBRAW_SUCCESS) return nullptr;

    // A6 完整解码:延迟全尺寸冲洗至 readFrame / readFrameScaled,使视口降采样
    // 可优先命中嵌入预览或 half_size=1 快速 16-bit 超像素冲洗;超工作集预算时
    // 在 open 阶段回退嵌入预览(保持 H5a 安全闸门)。
    if (m_fullDecode) {
        const int rawW = int(raw.imgdata.sizes.raw_width);
        const int rawH = int(raw.imgdata.sizes.raw_height);
        const bool withinBudget = fitsDecodeWorkingSet(QSize(rawW, rawH), 20);
        const int activeW = int(raw.imgdata.sizes.width);
        const int activeH = int(raw.imgdata.sizes.height);
        const int flip    = raw.imgdata.sizes.flip;
        const int outW    = (flip == 5 || flip == 6) ? activeH : activeW;
        const int outH    = (flip == 5 || flip == 6) ? activeW : activeH;
        if (withinBudget && outW > 0 && outH > 0) {
            return std::make_unique<RawLazyStream>(
                filePath, std::move(streamHolder), std::move(rawPtr), QSize(outW, outH));
        }
        raw.recycle();
        if (streamHolder->open(raw) != LIBRAW_SUCCESS)
            return nullptr;
        QImage image = unpackEmbeddedPreview(raw);
        if (image.isNull()) return nullptr;
        return std::make_unique<RawImageStream>(std::move(image));
    }

    QImage image = unpackEmbeddedPreview(raw);
    if (image.isNull()) return nullptr;
    return std::make_unique<RawImageStream>(std::move(image));
}

QStringList RawImageSource::supportedExtensions() const {
    return rawExtensions();
}

}  // namespace janus::core
