#include "RawImageSource.h"

#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/DecodePolicy.h"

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

QStringList rawExtensions() {
    return {
        QStringLiteral("3fr"),
        QStringLiteral("ari"),
        QStringLiteral("arw"),
        QStringLiteral("bay"),
        QStringLiteral("cr2"),
        QStringLiteral("cr3"),
        QStringLiteral("crw"),
        QStringLiteral("dcr"),
        QStringLiteral("dng"),
        QStringLiteral("erf"),
        QStringLiteral("fff"),
        QStringLiteral("iiq"),
        QStringLiteral("k25"),
        QStringLiteral("kdc"),
        QStringLiteral("mef"),
        QStringLiteral("mos"),
        QStringLiteral("mrw"),
        QStringLiteral("nef"),
        QStringLiteral("nrw"),
        QStringLiteral("orf"),
        QStringLiteral("pef"),
        QStringLiteral("raf"),
        QStringLiteral("raw"),
        QStringLiteral("rwl"),
        QStringLiteral("rw2"),
        QStringLiteral("sr2"),
        QStringLiteral("srf"),
        QStringLiteral("srw"),
        QStringLiteral("x3f"),
    };
}

}  // namespace

bool RawImageSource::canHandle(const QByteArray& /*magic*/, const QString& filePath) const {
    return rawExtensions().contains(normalizedExtension(filePath));
}

std::unique_ptr<IImageStream> RawImageSource::open(const QString& filePath) {
    if (!canHandle({}, filePath)) return nullptr;
    janus::base::HeavyWorkPermit permit;

    LibRaw raw;
#ifdef Q_OS_WIN
    const int openStatus = raw.open_file(reinterpret_cast<const wchar_t*>(filePath.utf16()));
#else
    const QByteArray pathBytes = filePath.toUtf8();
    const int openStatus = raw.open_file(pathBytes.constData());
#endif
    if (openStatus != LIBRAW_SUCCESS) return nullptr;

    // A6 完整解码:unpack + dcraw_process 全尺寸冲洗(耗时,跑在解码
    // 线程不卡 UI);任何一步失败回退嵌入预览,不让用户黑屏。
    if (m_fullDecode) {
        // H5a:解码前像素闸(审查发现 H5)——unpack 按【传感器缓冲】
        // raw_width×raw_height 分配、dcraw_process 再出全尺寸 RGBA64,畸形/巨幅
        // RAW(头声称超大传感器)可瞬时数 GB OOM。必须按 raw_width/raw_height
        // (unpack 分配的真实驱动)判,而非 iwidth/iheight(裁切后输出——畸形
        // 头可声称极小 active 区却保留巨大缓冲绕过);零/非法尺寸一并拒绝
        // (chooseTarget 把 0 当 FullSize)。超限则跳过全尺寸冲洗、回退嵌入预览
        // (Codex 复核 P1)。
        const int rawW = int(raw.imgdata.sizes.raw_width);
        const int rawH = int(raw.imgdata.sizes.raw_height);
        // LibRaw unpack/demosaic 中间面 + 16-bit processed image + QImage
        // 会重叠，按 20Bpp 峰值而非单纯像素数收口。
        const bool withinBudget =
            fitsDecodeWorkingSet(QSize(rawW, rawH), 20);
        // 16c:16-bit 冲洗保 RAW 源精度(设计 D7),经 bitmapThumbToImage
        // 16-bit 分支出 RGBA64;合法样张全像素验证留人工(无 RAW fixture)。
        raw.imgdata.params.output_bps = 16;
        raw.imgdata.params.gamm[0] = 1.0 / 2.4;   // sRGB 曲线,与 RAW 显影(RawDevelop)一致
        raw.imgdata.params.gamm[1] = 12.92;
        if (withinBudget
            && raw.unpack() == LIBRAW_SUCCESS
            && raw.dcraw_process() == LIBRAW_SUCCESS) {
            int fullStatus = LIBRAW_SUCCESS;
            RawThumb full(raw.dcraw_make_mem_image(&fullStatus));
            if (full && fullStatus == LIBRAW_SUCCESS) {
                QImage image = bitmapThumbToImage(*full);
                if (!image.isNull())
                    return std::make_unique<RawImageStream>(std::move(image));
            }
        }
        raw.recycle();   // 冲洗残留清理后重开走预览路径
#ifdef Q_OS_WIN
        if (raw.open_file(reinterpret_cast<const wchar_t*>(filePath.utf16()))
            != LIBRAW_SUCCESS)
            return nullptr;
#else
        if (raw.open_file(pathBytes.constData()) != LIBRAW_SUCCESS)
            return nullptr;
#endif
    }

    if (raw.unpack_thumb() != LIBRAW_SUCCESS) return nullptr;

    int thumbStatus = LIBRAW_SUCCESS;
    RawThumb thumb(raw.dcraw_make_mem_thumb(&thumbStatus));
    if (!thumb || thumbStatus != LIBRAW_SUCCESS) return nullptr;

    QImage image = thumbToImage(*thumb);
    if (image.isNull()) return nullptr;
    return std::make_unique<RawImageStream>(std::move(image));
}

QStringList RawImageSource::supportedExtensions() const {
    return rawExtensions();
}

}  // namespace janus::core
