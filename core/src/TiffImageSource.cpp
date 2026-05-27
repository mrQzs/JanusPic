#include "TiffImageSource.h"

#include <tiffio.h>

#include <QFileInfo>
#include <QImage>

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace janus::core {

namespace {

struct TiffDeleter {
    void operator()(TIFF* tiff) const noexcept {
        if (tiff) TIFFClose(tiff);
    }
};

using TiffHandle = std::unique_ptr<TIFF, TiffDeleter>;

class TiffImageStream final : public IImageStream {
public:
    TiffImageStream(QString filePath, int frameCount, QSize firstSize)
        : m_filePath(std::move(filePath)), m_frameCount(frameCount), m_firstSize(firstSize) {}

    QSize size() const noexcept override { return m_firstSize; }
    int   frameCount() const noexcept override { return m_frameCount; }
    QImage readFrame(int index) override { return decodeFrame(m_filePath, index); }

private:
    static QImage decodeFrame(const QString& filePath, int index);

    QString m_filePath;
    int     m_frameCount = 0;
    QSize   m_firstSize;
};

bool hasTiffMagic(const QByteArray& magic) {
    return magic.startsWith(QByteArray::fromHex("49492A00")) ||
           magic.startsWith(QByteArray::fromHex("4D4D002A")) ||
           magic.startsWith(QByteArray::fromHex("49492B00")) ||
           magic.startsWith(QByteArray::fromHex("4D4D002B"));
}

TiffHandle openTiff(const QString& filePath) {
#ifdef Q_OS_WIN
    return TiffHandle(TIFFOpenW(reinterpret_cast<const wchar_t*>(filePath.utf16()), "r"));
#else
    return TiffHandle(TIFFOpen(filePath.toUtf8().constData(), "r"));
#endif
}

bool readDimensions(TIFF* tiff, uint32_t& width, uint32_t& height) {
    width = 0;
    height = 0;
    return TIFFGetField(tiff, TIFFTAG_IMAGEWIDTH, &width) == 1 &&
           TIFFGetField(tiff, TIFFTAG_IMAGELENGTH, &height) == 1 &&
           width > 0 && height > 0;
}

bool fitsQImageDimensions(uint32_t width, uint32_t height) {
    return width <= uint32_t(std::numeric_limits<int>::max()) &&
           height <= uint32_t(std::numeric_limits<int>::max());
}

QImage rasterToImage(const std::vector<uint32_t>& raster, uint32_t width, uint32_t height) {
    if (!fitsQImageDimensions(width, height)) return {};

    QImage image(int(width), int(height), QImage::Format_ARGB32);
    if (image.isNull()) return {};

    for (uint32_t y = 0; y < height; ++y) {
        auto* dst = reinterpret_cast<QRgb*>(image.scanLine(int(y)));
        const uint32_t* src = raster.data() + (size_t(y) * width);
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t pixel = src[x];
            dst[x] = qRgba(TIFFGetR(pixel), TIFFGetG(pixel), TIFFGetB(pixel), TIFFGetA(pixel));
        }
    }
    return image;
}

QImage TiffImageStream::decodeFrame(const QString& filePath, int index) {
    if (index < 0) return {};
    TiffHandle tiff = openTiff(filePath);
    if (!tiff) return {};
    if (!TIFFSetDirectory(tiff.get(), static_cast<tdir_t>(index))) return {};

    uint32_t width = 0;
    uint32_t height = 0;
    if (!readDimensions(tiff.get(), width, height)) return {};
    constexpr size_t kMaxRgbaPixels = 268'435'456; // 1 GiB decode buffer guard.
    if (width > 0 && height > (std::numeric_limits<size_t>::max() / width)) return {};
    if ((size_t(width) * height) > kMaxRgbaPixels) return {};

    std::vector<uint32_t> raster(size_t(width) * height);
    if (!TIFFReadRGBAImageOriented(tiff.get(), width, height, raster.data(), ORIENTATION_TOPLEFT, 0)) {
        return {};
    }
    return rasterToImage(raster, width, height);
}

}  // namespace

bool TiffImageSource::canHandle(const QByteArray& magic, const QString& filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    return ext == QStringLiteral("tif") || ext == QStringLiteral("tiff") || hasTiffMagic(magic);
}

std::unique_ptr<IImageStream> TiffImageSource::open(const QString& filePath) {
    TiffHandle tiff = openTiff(filePath);
    if (!tiff) return nullptr;

    uint32_t width = 0;
    uint32_t height = 0;
    if (!readDimensions(tiff.get(), width, height)) return nullptr;
    if (!fitsQImageDimensions(width, height)) return nullptr;

    const tdir_t directoryCount = TIFFNumberOfDirectories(tiff.get());
    if (directoryCount == 0 || directoryCount > tdir_t(std::numeric_limits<int>::max())) {
        return nullptr;
    }

    return std::make_unique<TiffImageStream>(
        filePath, int(directoryCount), QSize(int(width), int(height)));
}

QStringList TiffImageSource::supportedExtensions() const {
    return {QStringLiteral("tif"), QStringLiteral("tiff")};
}

}  // namespace janus::core
