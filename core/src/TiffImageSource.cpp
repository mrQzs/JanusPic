#include "TiffImageSource.h"
#include "TiffPyramid.h"

#include "FloatNormalize.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/base/PerfTrace.h"
#include "janus/core/DecodePolicy.h"
#include "janus/core/ImageAttributes.h"

#include <tiffio.h>

#include <QColorSpace>
#include <QFileInfo>
#include <QImage>

#include <algorithm>
#include <cstdint>
#include <cstring>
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

QImage assemblePyramidLevel(const std::shared_ptr<const IImagePyramid>& pyramid, int level, qint64 budget) {
    janus::base::PerfScope trace("tiff.assemble_level");
    trace.outcome("failed");
    const auto sizes = pyramid->levelSizes();
    if (level < 0 || level >= sizes.size()
        || !fitsDecodeWorkingSet(sizes[level], 8, qint64(128) * 1024 * 1024, budget)) return {};
    const QSize size = sizes[level];
    QImage output;
    for (int y = 0; y < size.height(); y += 512) for (int x = 0; x < size.width(); x += 512) {
        const QRect region(x, y, std::min(512, size.width() - x), std::min(512, size.height() - y));
        const QImage tile = pyramid->readRegion(level, region);
        if (tile.size() != region.size()) return {};
        if (output.isNull()) {
            output = QImage(size, tile.format());
            if (output.isNull()) return {};
            output.setColorSpace(tile.colorSpace());
        }
        if (tile.format() != output.format()) return {};
        const int bytesPerPixel = tile.depth() / 8;
        janus::base::PerfScope copyTrace("tiff.assemble_tile_copy", {}, tile.sizeInBytes());
        for (int row = 0; row < tile.height(); ++row)
            std::memcpy(output.scanLine(y + row) + qsizetype(x) * bytesPerPixel,
                        tile.constScanLine(row), size_t(tile.width()) * bytesPerPixel);
    }
    trace.outcome(output.isNull() ? "failed" : "ok");
    return output;
}

class TiffImageStream final : public IImageStream, public ITiledImageStream {
public:
    TiffImageStream(QString filePath, QList<TiffPage> pages)
        : m_filePath(std::move(filePath)), m_pages(std::move(pages)) {}

    QSize size() const noexcept override { return m_pages.front().size; }
    int   frameCount() const noexcept override { return int(m_pages.size()); }
    QImage readFrame(int index) override {
        if (index < 0 || index >= m_pages.size()) return {};
        janus::base::HeavyWorkPermit permit;
        if (const auto provider = pyramid(index))
            return assemblePyramidLevel(provider, 0, kMaxDecodeWorkingSetBytes);
        return decodeFrame(m_filePath, m_pages[index].offset);
    }
    QImage readFrameScaled(int index, const QSize& target) override {
        if (index < 0 || index >= m_pages.size()) return {};
        const auto provider = pyramid(index);
        if (!provider) return IImageStream::readFrameScaled(index, target);
        const auto levels = provider->levelSizes();
        if (target.isEmpty() || (target.width() >= levels.front().width() && target.height() >= levels.front().height()))
            return readFrame(index);
        const QSize wanted = levels.front().scaled(target, Qt::KeepAspectRatio);
        int level = 0;
        for (int i = 1; i < levels.size(); ++i)
            if (levels[i].width() >= wanted.width() && levels[i].height() >= wanted.height()) level = i;
        // Use a level at least as detailed as the target. Upscaling a tiny
        // overview would silently misrepresent high-resolution thumbnails.
        QImage image = assemblePyramidLevel(provider, level, kMaxThumbnailFallbackBytes);
        if (image.isNull()) return {};
        if (image.size() == wanted) return image;
        janus::base::PerfScope scaleTrace("tiff.thumbnail_scale", {}, image.sizeInBytes());
        auto result = image.scaled(wanted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (result.isNull()) scaleTrace.outcome("failed");
        return result;
    }
    std::shared_ptr<const IImagePyramid> pyramid(int page) const override {
        return page >= 0 && page < m_pages.size() ? m_pages[page].pyramid : nullptr;
    }

private:
    static QImage decodeFrame(const QString& filePath, quint64 offset);

    QString m_filePath;
    QList<TiffPage> m_pages;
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

// T6.4 Codex 复核(高):TIFFStripSize/TIFFTileSize 按 tag 声明计算,
// 畸形档声明巨大 ROWSPERSTRIP/TILEWIDTH/TILELENGTH 可在像素护栏外触发
// GB 级块缓冲分配(bad_alloc/OOM)。分配前统一块级上限(128MB,并与
// readAll 口径一致);合法巨幅「单 strip 整图」档被拒走回退,记已知
// 限制(真实 deep/float TIFF 均合理 strip/tile 化)。deep 分支同型
// 同修(16b 片以来即有,32F 直读让原空帧档新进该路径后被审出)。
constexpr tmsize_t kMaxTiffBlockBytes = 128LL * 1024 * 1024;

bool blockSizeOk(tmsize_t blockSize) {
    return blockSize > 0 && blockSize <= kMaxTiffBlockBytes;
}

// ---- 16b:16-bit 直读路径(设计 D6)----
// 六维组合命中(Photometric RGB/MinIsBlack × bits=16 × SampleFormat UINT/缺省
// × spp 1/3/4 × PlanarConfig contig × strip/tile)出 RGBA64/Grayscale16;
// 未命中或读取失败返回空图,调用方回退既有 8-bit RGBA 路径(不比现状差)。
// Predictor/压缩/大小端由 libTIFF Encoded 接口天然抽象,不进判定。

struct DeepLayout {
    uint32_t width = 0;
    uint32_t height = 0;
    uint16_t spp = 0;
    bool     gray = false;
};

bool matchesDeepLayout(TIFF* tiff, DeepLayout& layout) {
    if (!readDimensions(tiff, layout.width, layout.height)) return false;

    uint16_t bits = 0, sampleFormat = SAMPLEFORMAT_UINT, planar = PLANARCONFIG_CONTIG;
    uint16_t orientation = ORIENTATION_TOPLEFT, spp = 0, photometric = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLEFORMAT, &sampleFormat);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_PLANARCONFIG, &planar);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_ORIENTATION, &orientation);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLESPERPIXEL, &spp);
    if (TIFFGetField(tiff, TIFFTAG_PHOTOMETRIC, &photometric) != 1) return false;

    if (bits != 16 || sampleFormat != SAMPLEFORMAT_UINT) return false;
    if (planar != PLANARCONFIG_CONTIG) return false;
    // 非 TopLeft 朝向交回退路径翻正(罕见形态,降 8 换方向正确)。
    if (orientation != ORIENTATION_TOPLEFT) return false;

    if (photometric == PHOTOMETRIC_MINISBLACK && spp == 1) {
        layout.gray = true;
    } else if (photometric == PHOTOMETRIC_RGB && (spp == 3 || spp == 4)) {
        if (spp == 4) {
            // 预乘 alpha(ASSOCALPHA)交回退路径反预乘;未声明/UNASSALPHA/
            // UNSPECIFIED 按非预乘 alpha 直读(与 Qt tiff handler 同宽容度)。
            uint16_t count = 0;
            uint16_t* extras = nullptr;
            if (TIFFGetField(tiff, TIFFTAG_EXTRASAMPLES, &count, &extras) == 1 &&
                count >= 1 && extras && extras[0] == EXTRASAMPLE_ASSOCALPHA) {
                return false;
            }
        }
    } else {
        return false;
    }
    layout.spp = spp;
    return true;
}

void copyDeepRow(const uint16_t* src, const DeepLayout& layout, QImage& img,
                 uint32_t y, uint32_t xStart, uint32_t count) {
    if (layout.gray) {
        auto* dst = reinterpret_cast<quint16*>(img.scanLine(int(y))) + xStart;
        std::copy(src, src + count, dst);
        return;
    }
    auto* dst = reinterpret_cast<QRgba64*>(img.scanLine(int(y))) + xStart;
    if (layout.spp == 3) {
        for (uint32_t x = 0; x < count; ++x)
            dst[x] = qRgba64(src[x * 3], src[x * 3 + 1], src[x * 3 + 2], 0xFFFF);
    } else {
        for (uint32_t x = 0; x < count; ++x)
            dst[x] = qRgba64(src[x * 4], src[x * 4 + 1], src[x * 4 + 2], src[x * 4 + 3]);
    }
}

bool readDeepStrips(TIFF* tiff, const DeepLayout& layout, QImage& img) {
    uint32_t rowsPerStrip = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_ROWSPERSTRIP, &rowsPerStrip);
    if (rowsPerStrip == 0) return false;
    const tmsize_t stripSize = TIFFStripSize(tiff);
    if (!blockSizeOk(stripSize)) return false;
    std::vector<uint8_t> buf(static_cast<size_t>(stripSize));
    const size_t rowBytes = size_t(layout.width) * layout.spp * 2;
    const uint32_t stripCount = TIFFNumberOfStrips(tiff);
    for (uint32_t strip = 0; strip < stripCount; ++strip) {
        const uint32_t yStart = strip * rowsPerStrip;
        if (yStart >= layout.height) break;
        const tmsize_t got = TIFFReadEncodedStrip(tiff, strip, buf.data(), stripSize);
        if (got < 0) return false;
        const uint32_t rows = std::min(rowsPerStrip, layout.height - yStart);
        if (size_t(got) < rowBytes * rows) return false;  // 尾 strip 数据不足即坏档
        for (uint32_t r = 0; r < rows; ++r) {
            copyDeepRow(reinterpret_cast<const uint16_t*>(buf.data() + size_t(r) * rowBytes),
                        layout, img, yStart + r, 0, layout.width);
        }
    }
    return true;
}

bool readDeepTiles(TIFF* tiff, const DeepLayout& layout, QImage& img) {
    uint32_t tileWidth = 0, tileLength = 0;
    TIFFGetField(tiff, TIFFTAG_TILEWIDTH, &tileWidth);
    TIFFGetField(tiff, TIFFTAG_TILELENGTH, &tileLength);
    if (tileWidth == 0 || tileLength == 0) return false;
    const tmsize_t tileSize = TIFFTileSize(tiff);
    if (!blockSizeOk(tileSize)) return false;
    const size_t tileRowBytes = size_t(tileWidth) * layout.spp * 2;
    // 畸形 tag 防御(与 strip 分支坏档判定对等):声称的 tile 几何若大于实际
    // tile 缓冲,copyDeepRow 会按 tileRowBytes 行距越界读——判坏档回退。
    // 除法比较,避免恶意超大 tile 尺寸下乘法回绕绕过判定。
    if (static_cast<size_t>(tileSize) / tileLength < tileRowBytes) return false;
    std::vector<uint8_t> buf(static_cast<size_t>(tileSize));
    for (uint32_t ty = 0; ty < layout.height; ty += tileLength) {
        for (uint32_t tx = 0; tx < layout.width; tx += tileWidth) {
            const tmsize_t got =
                TIFFReadTile(tiff, buf.data(), tx, ty, uint32_t(0), uint16_t(0));
            if (got < 0) return false;
            const uint32_t rows = std::min(tileLength, layout.height - ty);
            const uint32_t cols = std::min(tileWidth, layout.width - tx);  // 边缘 tile 裁剪
            if (static_cast<size_t>(got) < tileRowBytes * rows) return false;
            for (uint32_t r = 0; r < rows; ++r) {
                copyDeepRow(
                    reinterpret_cast<const uint16_t*>(buf.data() + size_t(r) * tileRowBytes),
                    layout, img, ty + r, tx, cols);
            }
        }
    }
    return true;
}

QImage tryDecodeDeep(TIFF* tiff) {
    DeepLayout layout;
    if (!matchesDeepLayout(tiff, layout)) return {};
    if (!fitsQImageDimensions(layout.width, layout.height)) return {};
    if (!fitsDecodeWorkingSet(QSize(int(layout.width), int(layout.height)), 8,
                              qint64(kMaxTiffBlockBytes)))
        return {};

    QImage img(int(layout.width), int(layout.height),
               layout.gray ? QImage::Format_Grayscale16 : QImage::Format_RGBA64);
    if (img.isNull()) return {};
    const bool ok = TIFFIsTiled(tiff) ? readDeepTiles(tiff, layout, img)
                                      : readDeepStrips(tiff, layout, img);
    return ok ? img : QImage();
}

// ---- T6.4:32F float 直读(设计 T6 §2.4)----
// 布局白名单(bits=32 × IEEEFP × contig × TopLeft × gray1/RGB3/4)命中
// 出归一 8bit 帧;未命中回退既有降 8 路径(对 32F 同样无能 → 空帧错误
// 态,与现状一致不劣化)。两遍 strip/tile 读:第一遍仅统计(颜色样本,
// alpha 不参与),第二遍映射写入——中间缓冲仅块大小,免全图 float 驻留。

struct FloatLayout {
    uint32_t width  = 0;
    uint32_t height = 0;
    uint16_t spp    = 0;
    bool     gray   = false;
};

bool matchesFloatLayout(TIFF* tiff, FloatLayout& layout) {
    if (!readDimensions(tiff, layout.width, layout.height)) return false;

    uint16_t bits = 0, sampleFormat = SAMPLEFORMAT_UINT, planar = PLANARCONFIG_CONTIG;
    uint16_t orientation = ORIENTATION_TOPLEFT, spp = 0, photometric = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_BITSPERSAMPLE, &bits);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLEFORMAT, &sampleFormat);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_PLANARCONFIG, &planar);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_ORIENTATION, &orientation);
    TIFFGetFieldDefaulted(tiff, TIFFTAG_SAMPLESPERPIXEL, &spp);
    if (TIFFGetField(tiff, TIFFTAG_PHOTOMETRIC, &photometric) != 1) return false;

    if (bits != 32 || sampleFormat != SAMPLEFORMAT_IEEEFP) return false;
    if (planar != PLANARCONFIG_CONTIG) return false;
    if (orientation != ORIENTATION_TOPLEFT) return false;

    if (photometric == PHOTOMETRIC_MINISBLACK && spp == 1) {
        layout.gray = true;
    } else if (photometric == PHOTOMETRIC_RGB && (spp == 3 || spp == 4)) {
        if (spp == 4) {
            // 预乘 alpha 的 float 归一语义(un-premul 时机)复杂且无真实
            // 需求先例:不进白名单,走回退(与 planar 同待遇)。
            uint16_t  count  = 0;
            uint16_t* extras = nullptr;
            if (TIFFGetField(tiff, TIFFTAG_EXTRASAMPLES, &count, &extras) == 1 &&
                count >= 1 && extras && extras[0] == EXTRASAMPLE_ASSOCALPHA) {
                return false;
            }
        }
    } else {
        return false;
    }
    layout.spp = spp;
    return true;
}

// 行遍历器:fn(rowPtr, y, xStart, count)——count 已按边缘裁剪,tile 的
// padding 区不外流(否则污染 min/max 统计)。
template <typename RowFn>
bool forEachFloatRowStrips(TIFF* tiff, const FloatLayout& layout, RowFn fn) {
    uint32_t rowsPerStrip = 0;
    TIFFGetFieldDefaulted(tiff, TIFFTAG_ROWSPERSTRIP, &rowsPerStrip);
    if (rowsPerStrip == 0) return false;
    const tmsize_t stripSize = TIFFStripSize(tiff);
    if (!blockSizeOk(stripSize)) return false;
    std::vector<uint8_t> buf(static_cast<size_t>(stripSize));
    const size_t rowBytes = size_t(layout.width) * layout.spp * 4;
    const uint32_t stripCount = TIFFNumberOfStrips(tiff);
    for (uint32_t strip = 0; strip < stripCount; ++strip) {
        const uint32_t yStart = strip * rowsPerStrip;
        if (yStart >= layout.height) break;
        const tmsize_t got = TIFFReadEncodedStrip(tiff, strip, buf.data(), stripSize);
        if (got < 0) return false;
        const uint32_t rows = std::min(rowsPerStrip, layout.height - yStart);
        if (size_t(got) < rowBytes * rows) return false;
        for (uint32_t r = 0; r < rows; ++r) {
            fn(reinterpret_cast<const float*>(buf.data() + size_t(r) * rowBytes),
               yStart + r, uint32_t(0), layout.width);
        }
    }
    return true;
}

template <typename RowFn>
bool forEachFloatRowTiles(TIFF* tiff, const FloatLayout& layout, RowFn fn) {
    uint32_t tileWidth = 0, tileLength = 0;
    TIFFGetField(tiff, TIFFTAG_TILEWIDTH, &tileWidth);
    TIFFGetField(tiff, TIFFTAG_TILELENGTH, &tileLength);
    if (tileWidth == 0 || tileLength == 0) return false;
    const tmsize_t tileSize = TIFFTileSize(tiff);
    if (!blockSizeOk(tileSize)) return false;
    const size_t tileRowBytes = size_t(tileWidth) * layout.spp * 4;
    // 畸形 tag 防御(与 deep 分支对等):除法比较防乘法回绕。
    if (static_cast<size_t>(tileSize) / tileLength < tileRowBytes) return false;
    std::vector<uint8_t> buf(static_cast<size_t>(tileSize));
    for (uint32_t ty = 0; ty < layout.height; ty += tileLength) {
        for (uint32_t tx = 0; tx < layout.width; tx += tileWidth) {
            const tmsize_t got =
                TIFFReadTile(tiff, buf.data(), tx, ty, uint32_t(0), uint16_t(0));
            if (got < 0) return false;
            const uint32_t rows = std::min(tileLength, layout.height - ty);
            const uint32_t cols = std::min(tileWidth, layout.width - tx);
            if (static_cast<size_t>(got) < tileRowBytes * rows) return false;
            for (uint32_t r = 0; r < rows; ++r) {
                fn(reinterpret_cast<const float*>(buf.data() +
                                                  size_t(r) * tileRowBytes),
                   ty + r, tx, cols);
            }
        }
    }
    return true;
}

QImage tryDecodeFloat(TIFF* tiff) {
    FloatLayout layout;
    if (!matchesFloatLayout(tiff, layout)) return {};
    if (!fitsQImageDimensions(layout.width, layout.height)) return {};
    if (!fitsDecodeWorkingSet(QSize(int(layout.width), int(layout.height)), 8,
                              qint64(kMaxTiffBlockBytes)))
        return {};

    const bool tiled = TIFFIsTiled(tiff);
    const int  colorSamples = layout.gray ? 1 : 3;

    // 第一遍:仅统计颜色样本(alpha 不参与——设计 §2.4 二审语义)。
    floatnorm::Accumulator acc;
    auto accumulateRow = [&](const float* row, uint32_t /*y*/,
                             uint32_t /*xStart*/, uint32_t count) {
        acc.addStridedPixels(row, count, layout.spp, colorSamples);
    };
    if (!(tiled ? forEachFloatRowTiles(tiff, layout, accumulateRow)
                : forEachFloatRowStrips(tiff, layout, accumulateRow)))
        return {};
    const floatnorm::NormParams params = floatnorm::paramsFor(acc);

    // 第二遍:映射写入(libtiff strip/tile 读取可随机重访)。
    const QImage::Format fmt = layout.gray ? QImage::Format_Grayscale8
                               : layout.spp == 4 ? QImage::Format_RGBA8888
                                                 : QImage::Format_RGB888;
    QImage img(int(layout.width), int(layout.height), fmt);
    if (img.isNull()) return {};
    const int outChannels = layout.gray ? 1 : (layout.spp == 4 ? 4 : 3);
    auto mapRow = [&](const float* row, uint32_t y, uint32_t xStart,
                      uint32_t count) {
        uchar* dst = img.scanLine(int(y)) + size_t(xStart) * outChannels;
        for (uint32_t x = 0; x < count; ++x) {
            const float* px = row + size_t(x) * layout.spp;
            for (int c = 0; c < colorSamples; ++c)
                *dst++ = floatnorm::mapColor(px[c], params);
            if (!layout.gray && layout.spp == 4)
                *dst++ = floatnorm::mapAlpha(px[3]);
        }
    };
    if (!(tiled ? forEachFloatRowTiles(tiff, layout, mapRow)
                : forEachFloatRowStrips(tiff, layout, mapRow)))
        return {};
    return img;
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

// T7.2:ICC tag 如实提取到帧元数据(转换单点在 DocumentSession worker,
// 设计 T7 §2.2:源只负责提取)。长度钳 16MB 防畸形声明拉大分配;解析
// 失败(CMYK/畸形 profile)不设,维持现状语义。
void applyIccProfile(TIFF* tiff, QImage& img) {
    uint32_t len = 0;
    void* data = nullptr;
    if (!TIFFGetField(tiff, TIFFTAG_ICCPROFILE, &len, &data) || !data || len == 0)
        return;
    constexpr uint32_t kMaxIccBytes = 16u * 1024 * 1024;
    if (len > kMaxIccBytes) return;
    const QColorSpace cs = QColorSpace::fromIccProfile(
        QByteArray(static_cast<const char*>(data), int(len)));
    if (cs.isValid()) img.setColorSpace(cs);
}

QImage TiffImageStream::decodeFrame(const QString& filePath, quint64 offset) {
    if (!offset) return {};
    TiffHandle tiff = openTiff(filePath);
    if (!tiff) return {};
    if (!TIFFSetSubDirectory(tiff.get(), offset)) return {};

    // 16-bit 直读:命中出 RGBA64/Grayscale16(自带尺寸守卫),未命中回退降 8。
    if (QImage deep = tryDecodeDeep(tiff.get()); !deep.isNull()) {
        applyIccProfile(tiff.get(), deep);   // T7.2(灰度帧由 worker 白名单跳过归一)
        return deep;
    }

    // T6.4:32F float 直读(科研值域归一,自带尺寸守卫)——此前 32F 落
    // 降 8 路径被 TIFFReadRGBAImage 拒(32-bit 样本)成空帧错误态。
    // T7:32F 分支**不提取 ICC**(FloatNormalize 值域拉伸无色彩管理语义,
    // 设计 §1 G3 豁免锁定)。
    if (QImage f = tryDecodeFloat(tiff.get()); !f.isNull()) return f;

    uint32_t width = 0;
    uint32_t height = 0;
    if (!readDimensions(tiff.get(), width, height)) return {};
    // raster(4Bpp) 与最终 QImage(4Bpp) 同时存活，再预留一个最大
    // strip/tile 缓冲，不再只给 raster 自身算 1GiB。
    if (!fitsQImageDimensions(width, height) ||
        !fitsDecodeWorkingSet(QSize(int(width), int(height)), 8,
                              qint64(kMaxTiffBlockBytes)))
        return {};

    std::vector<uint32_t> raster(size_t(width) * height);
    if (!TIFFReadRGBAImageOriented(tiff.get(), width, height, raster.data(), ORIENTATION_TOPLEFT, 0)) {
        return {};
    }
    QImage img = rasterToImage(raster, width, height);
    if (!img.isNull()) applyIccProfile(tiff.get(), img);   // T7.2
    return img;
}

}  // namespace

bool TiffImageSource::canHandle(const QByteArray& magic, const QString& filePath) const {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (isRawExtension(ext)) return false;
    return ext == QStringLiteral("tif") || ext == QStringLiteral("tiff") || hasTiffMagic(magic);
}

std::unique_ptr<IImageStream> TiffImageSource::open(const QString& filePath) {
    auto pages = indexTiffPages(filePath);
    return pages.isEmpty() ? nullptr : std::make_unique<TiffImageStream>(filePath, std::move(pages));
}

QStringList TiffImageSource::supportedExtensions() const {
    return {QStringLiteral("tif"), QStringLiteral("tiff")};
}

}  // namespace janus::core
