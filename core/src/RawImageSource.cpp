#include "RawImageSource.h"

#include <libraw/libraw.h>

#include <QFileInfo>
#include <QImage>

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
        raw.imgdata.params.output_bps = 8;   // 显式 8-bit:锁定与转换假设一致
        if (raw.unpack() == LIBRAW_SUCCESS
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
