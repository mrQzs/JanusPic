#include "janus/core/SafeSaver.h"

#include "janus/core/ImageExportSafety.h"

#if JANUS_HAS_LIBEXIF
#include <libexif/exif-content.h>
#include <libexif/exif-data.h>
#include <libexif/exif-entry.h>
#include <libexif/exif-ifd.h>
#include <libexif/exif-loader.h>
#include <libexif/exif-mem.h>
#include <libexif/exif-tag.h>
#endif

#include <QBuffer>
#include <QByteArray>
#include <QColorSpace>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageWriter>
#include <QSaveFile>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace janus::core {

namespace {

// 后缀 -> QImageWriter 规范格式名（与 QuickSaver 同规则）。
QByteArray writerFormat(const QString& suffix) {
    const QString s = suffix.toLower();
    if (s == QStringLiteral("jpg") || s == QStringLiteral("jpeg")) return QByteArrayLiteral("jpeg");
    if (s == QStringLiteral("tif") || s == QStringLiteral("tiff")) return QByteArrayLiteral("tiff");
    return s.toLatin1();
}

#if JANUS_HAS_LIBEXIF

// exif_data_save_data 的输出缓冲由 exif-12.dll(Release CRT)分配;Debug
// 构建下本模块的 std::free 走 ucrtbased 堆,跨堆释放是 UB(触发
// _CrtIsValidHeapPointer 断言弹窗,无人值守环境曾与输入法服务死锁挂起)。
// 必须经 libexif 自身分配器同侧释放。
void exifFree(void* p) {
    if (!p) return;
    ExifMem* mem = exif_mem_new_default();   // 其 free 指针位于 libexif DLL 内
    if (!mem) return;                        // OOM:宁泄漏勿空指针调用
    exif_mem_free(mem, p);
    exif_mem_unref(mem);
}

// 与 ImageMetadata.cpp 同法：ExifLoader 分块喂入，绕开 fopen 对 Windows
// Unicode 路径的限制，拿到完整 EXIF 块即提前停止。
ExifData* loadExif(const QString& filePath) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;

    ExifLoader* loader = exif_loader_new();
    if (!loader) return nullptr;

    constexpr qint64 kChunk = 64 * 1024;
    QByteArray chunk;
    while (!(chunk = f.read(kChunk)).isEmpty()) {
        const auto more = exif_loader_write(
            loader, reinterpret_cast<unsigned char*>(chunk.data()),
            static_cast<unsigned int>(chunk.size()));
        if (more == 0) break;
    }

    ExifData* data = exif_loader_get_data(loader);   // 调用方负责 unref
    exif_loader_unref(loader);
    return data;
}

// 把 src 中 (ifd, tag) 条目按原始字节复制进 dst。dst 与 src 字节序一致时
// 多字节值（SHORT/RATIONAL）原样拷贝即安全。条目缺失则无操作。
void copyEntry(ExifData* src, ExifData* dst, ExifIfd ifd, ExifTag tag) {
    ExifContent* sc = src->ifd[ifd];
    if (!sc) return;
    ExifEntry* se = exif_content_get_entry(sc, tag);
    if (!se || !se->data || se->size == 0) return;

    ExifMem* mem = exif_mem_new_default();
    ExifEntry* de = exif_entry_new_mem(mem);
    void* buf = exif_mem_alloc(mem, se->size);
    std::memcpy(buf, se->data, se->size);
    de->data       = static_cast<unsigned char*>(buf);
    de->size       = se->size;
    de->tag        = se->tag;
    de->components = se->components;
    de->format     = se->format;
    exif_content_add_entry(dst->ifd[ifd], de);
    exif_mem_unref(mem);
    exif_entry_unref(de);
}

// 从原文件 EXIF 中按白名单提取拍摄参数，序列化为带 "Exif\0\0" 前缀的 blob。
// 白名单之外（GPS、机身/镜头序列号、MakerNote、注释等）默认拒绝，不会复制。
// 无 EXIF / 序列化失败返回空（调用方退化为全擦除输出）。
QByteArray sanitizedExifBlob(const QString& sourcePath) {
    ExifData* src = loadExif(sourcePath);
    if (!src) return {};

    ExifData* dst = exif_data_new();
    exif_data_set_option(dst, EXIF_DATA_OPTION_FOLLOW_SPECIFICATION);
    exif_data_set_data_type(dst, EXIF_DATA_TYPE_COMPRESSED);
    exif_data_set_byte_order(dst, exif_data_get_byte_order(src));

    copyEntry(src, dst, EXIF_IFD_0, EXIF_TAG_MAKE);
    copyEntry(src, dst, EXIF_IFD_0, EXIF_TAG_MODEL);
    // 注意：不复制 Orientation——传入的像素已应用显示朝向，回填会导致二次旋转。
    static constexpr ExifTag kExifIfdWhitelist[] = {
        EXIF_TAG_DATE_TIME_ORIGINAL,
        EXIF_TAG_EXPOSURE_TIME,
        EXIF_TAG_FNUMBER,
        EXIF_TAG_ISO_SPEED_RATINGS,
        EXIF_TAG_FOCAL_LENGTH,
        static_cast<ExifTag>(0xA432),   // LensSpecification
        static_cast<ExifTag>(0xA433),   // LensMake
        static_cast<ExifTag>(0xA434),   // LensModel（序列号 0xA435 故意排除）
    };
    for (ExifTag t : kExifIfdWhitelist) copyEntry(src, dst, EXIF_IFD_EXIF, t);
    exif_data_unref(src);

    exif_data_fix(dst);   // 补齐规范强制 tag（ExifVersion 等，无隐私内容）

    unsigned char* blob = nullptr;
    unsigned int len = 0;
    exif_data_save_data(dst, &blob, &len);
    exif_data_unref(dst);
    if (!blob || len == 0) {
        exifFree(blob);
        return {};
    }
    QByteArray out(reinterpret_cast<const char*>(blob), static_cast<int>(len));
    exifFree(blob);
    return out;
}

// 在 JPEG 字节流 SOI 后插入 APP1(EXIF) 段。blob 已自带 "Exif\0\0" 前缀。
// 超出 APP1 64KB 上限或非 JPEG 流时原样返回（放弃回填，不破坏输出）。
QByteArray spliceApp1(const QByteArray& jpeg, const QByteArray& exifBlob) {
    if (jpeg.size() < 2
        || static_cast<unsigned char>(jpeg[0]) != 0xFF
        || static_cast<unsigned char>(jpeg[1]) != 0xD8) return jpeg;
    const int segLen = exifBlob.size() + 2;   // 长度字段含自身 2 字节
    if (segLen > 0xFFFF) return jpeg;

    QByteArray out;
    out.reserve(jpeg.size() + exifBlob.size() + 4);
    out.append(jpeg.constData(), 2);
    out.append(static_cast<char>(0xFF));
    out.append(static_cast<char>(0xE1));
    out.append(static_cast<char>((segLen >> 8) & 0xFF));
    out.append(static_cast<char>(segLen & 0xFF));
    out.append(exifBlob);
    out.append(jpeg.constData() + 2, jpeg.size() - 2);
    return out;
}

#endif  // JANUS_HAS_LIBEXIF

}  // namespace

bool SafeSaver::keepShootingSupported() noexcept {
#if JANUS_HAS_LIBEXIF
    return true;
#else
    return false;
#endif
}

SafeSaver::Result SafeSaver::save(const QImage& image, const QString& sourcePath,
                                  const QString& targetPath, Strategy strategy,
                                  int quality) {
    if (image.isNull() || targetPath.isEmpty()) return Result::Failed;
    const QString suffix = QFileInfo(targetPath).suffix();
    if (!canExportWithoutDroppingAlpha(image, suffix)) return Result::Failed;
    const QByteArray format = writerFormat(suffix);

    // 先在内存编码：编码失败（如未知后缀）时不会产生任何磁盘副作用。
    QByteArray encoded;
    {
        // QImageWriter serializes QImage::text() too; decoding/re-encoding alone
        // does not erase Author, Comment, PNG XMP, etc. Qt 6.10 setText(key, {})
        // inserts an empty value instead of removing the key. A fresh read-only
        // wrapper supplies empty text/offset metadata without copying full-size
        // pixels or changing the caller. Keep an owning lease until the
        // synchronous writer and this wrapper have both finished using its data.
        const QImage sourceLease = image;
        QImage clean(sourceLease.constBits(), sourceLease.width(), sourceLease.height(),
                     sourceLease.bytesPerLine(), sourceLease.format());
        if (clean.isNull()) return Result::Failed;
        // These attributes interpret pixel values and physical scale; removing
        // an ICC profile or indexed palette would change the saved appearance.
        clean.setColorTable(sourceLease.colorTable());
        clean.setColorSpace(sourceLease.colorSpace());
        clean.setDotsPerMeterX(sourceLease.dotsPerMeterX());
        clean.setDotsPerMeterY(sourceLease.dotsPerMeterY());
        clean.setDevicePixelRatio(sourceLease.devicePixelRatio());
        QBuffer buffer(&encoded);
        buffer.open(QIODevice::WriteOnly);
        QImageWriter writer(&buffer, format);
        if (format == "png") writer.setCompression(11);
        else if (quality > 0) writer.setQuality(std::clamp(quality, 1, 100));
        if (!writer.write(clean)) return Result::Failed;
    }

    bool keptShooting = false;
#if JANUS_HAS_LIBEXIF
    if (strategy == Strategy::KeepShooting && !sourcePath.isEmpty()
        && format == "jpeg") {
        const QByteArray blob = sanitizedExifBlob(sourcePath);
        if (!blob.isEmpty()) {
            const QByteArray spliced = spliceApp1(encoded, blob);
            keptShooting = spliced.size() != encoded.size();   // 真正插入了 APP1 才算保留
            encoded = spliced;
        }
        // 原文件无 EXIF / 序列化失败 / 超 APP1 上限：保持纯净输出（退化为全擦除）
    }
#else
    Q_UNUSED(sourcePath);
    Q_UNUSED(strategy);
#endif

    // 原子落盘：QSaveFile 先写临时文件，commit 时替换目标；
    // 中途任何失败 cancelWriting，既有目标文件保持原样。
    QSaveFile out(targetPath);
    if (!out.open(QIODevice::WriteOnly)) return Result::Failed;
    if (out.write(encoded) != encoded.size()) {
        out.cancelWriting();
        return Result::Failed;
    }
    if (!out.commit()) return Result::Failed;
    return keptShooting ? Result::SavedKeptShooting : Result::SavedClean;
}

}  // namespace janus::core
