#include "janus/core/ImageMetadata.h"

#include "LibExifLoader.h"
#include "janus/core/MetadataPrivacy.h"

#if JANUS_HAS_LIBEXIF
#include <libexif/exif-content.h>
#include <libexif/exif-data.h>
#include <libexif/exif-entry.h>
#include <libexif/exif-ifd.h>
#include <libexif/exif-tag.h>
#include <libexif/exif-utils.h>
#endif

#include <QByteArray>
#include <QFile>

namespace janus::core {

#if JANUS_HAS_LIBEXIF
namespace {

// 取某 IFD 中指定 tag 的可读值；不存在返回空串。
// EXIF ASCII 字段名义上是 7-bit，但厂商常写 Latin-1（如带重音的相机名）。
// 先按 UTF-8 解，若出现替换字符（U+FFFD）说明不是合法 UTF-8，退回 Latin-1。
QString decodeExifText(const char* buf) {
    const QString utf8 = QString::fromUtf8(buf);
    if (utf8.contains(QChar(0xFFFD))) return QString::fromLatin1(buf).trimmed();
    return utf8.trimmed();
}

QString entryValue(ExifData* data, ExifIfd ifd, ExifTag tag) {
    ExifContent* content = data->ifd[ifd];
    if (!content) return {};
    ExifEntry* entry = exif_content_get_entry(content, tag);
    if (!entry) return {};
    char buf[1024];
    buf[0] = '\0';
    exif_entry_get_value(entry, buf, sizeof(buf));
    return decodeExifText(buf);
}

// IFD → 展示分组。EXIF IFD 中镜头相关 tag（EXIF 2.3 0xA432~0xA435：
// LensSpecification/LensMake/LensModel/LensSerialNumber）单独归"镜头"组。
ExifGroup groupFor(ExifIfd ifd, ExifTag tag) {
    switch (ifd) {
    case EXIF_IFD_0:
        return ExifGroup::Basic;
    case EXIF_IFD_EXIF: {
        const quint16 t = static_cast<quint16>(tag);
        if (t >= 0xA432 && t <= 0xA435) return ExifGroup::Lens;
        return ExifGroup::Camera;
    }
    case EXIF_IFD_GPS:
        return ExifGroup::Gps;
    default:   // 缩略图 IFD1 / 互操作 IFD
        return ExifGroup::Misc;
    }
}

// 累积全部条目到列表（C 回调，userData 指向输出列表）。
void collectEntry(ExifEntry* entry, void* userData) {
    auto* out = static_cast<QList<ExifEntryInfo>*>(userData);
    char buf[1024];
    buf[0] = '\0';
    exif_entry_get_value(entry, buf, sizeof(buf));
    const QString value = decodeExifText(buf);
    if (value.isEmpty()) return;
    const ExifIfd ifd = exif_entry_get_ifd(entry);
    const char* name = exif_tag_get_name_in_ifd(entry->tag, ifd);
    const QString key = name
        ? QString::fromUtf8(name)
        : QStringLiteral("0x%1").arg(entry->tag, 4, 16, QLatin1Char('0'));
    ExifEntryInfo info;
    info.group = groupFor(ifd, entry->tag);
    info.tag   = static_cast<quint16>(entry->tag);
    info.key   = key;
    info.value = value;
    out->append(info);
}

void collectContent(ExifContent* content, void* userData) {
    exif_content_foreach_entry(content, collectEntry, userData);
}

// 用 ExifLoader 从内存分块喂入：避免 exif_data_new_from_file 的 fopen 对
// Windows Unicode 路径的限制，并在拿到足够数据后提前停止（不整块读大图）。
ExifData* loadExif(const QString& filePath, bool* authoritativeEmptyOut = nullptr) {
    return detail::loadExifFromFile(filePath, authoritativeEmptyOut);
}

}  // namespace
#endif  // JANUS_HAS_LIBEXIF

ImageMetadata readImageMetadata(const QString& filePath) {
    ImageMetadata meta;
#if JANUS_HAS_LIBEXIF
    if (filePath.isEmpty()) return meta;
    bool authoritativeEmpty = false;
    ExifData* data = loadExif(filePath, &authoritativeEmpty);
    if (!data) return authoritativeEmpty ? meta : readContainerImageMetadata(filePath);

    // 先收集全部条目：exif_loader_get_data 可能返回一个非空 ExifData，但因数据
    // 截断/非法 TIFF 头而没有任何有效条目。据实际条目判定 hasExif，避免把残缺
    // 解析误报为"有 EXIF"（否则 UI 进入有 EXIF 路径却展示空表）。
    exif_data_foreach_content(data, collectContent, &meta.all);
    if (meta.all.isEmpty()) {
        exif_data_unref(data);
        return meta;   // 空快照（hasExif=false）
    }
    meta.hasExif = true;

    meta.cameraMake       = entryValue(data, EXIF_IFD_0,    EXIF_TAG_MAKE);
    meta.cameraModel      = entryValue(data, EXIF_IFD_0,    EXIF_TAG_MODEL);
    meta.dateTimeOriginal = entryValue(data, EXIF_IFD_EXIF, EXIF_TAG_DATE_TIME_ORIGINAL);
    meta.exposureTime     = entryValue(data, EXIF_IFD_EXIF, EXIF_TAG_EXPOSURE_TIME);
    meta.fNumber          = entryValue(data, EXIF_IFD_EXIF, EXIF_TAG_FNUMBER);
    meta.focalLength      = entryValue(data, EXIF_IFD_EXIF, EXIF_TAG_FOCAL_LENGTH);
    meta.isoSpeed         = entryValue(data, EXIF_IFD_EXIF, EXIF_TAG_ISO_SPEED_RATINGS);
    // GPS 纬经度 tag 在 GPS IFD 命名空间（具名常量是 #define 的 int，需显式转 ExifTag）。
    meta.gpsLatitude      = entryValue(data, EXIF_IFD_GPS, static_cast<ExifTag>(EXIF_TAG_GPS_LATITUDE));
    meta.gpsLongitude     = entryValue(data, EXIF_IFD_GPS, static_cast<ExifTag>(EXIF_TAG_GPS_LONGITUDE));

    // orientation 需要数值 1..8。守卫 data 非空、size 足够再读，并钳制取值范围，
    // 防止异常 entry（data==nullptr / size<2）导致越界读或非法朝向值。
    if (ExifContent* c0 = data->ifd[EXIF_IFD_0]) {
        if (ExifEntry* oe = exif_content_get_entry(c0, EXIF_TAG_ORIENTATION)) {
            if (oe->format == EXIF_FORMAT_SHORT && oe->components >= 1
                && oe->data && oe->size >= exif_format_get_size(EXIF_FORMAT_SHORT)) {
                const int o = static_cast<int>(
                    exif_get_short(oe->data, exif_data_get_byte_order(data)));
                if (o >= 1 && o <= 8) meta.orientation = o;
            }
        }
    }

    exif_data_unref(data);
    return meta;
#else
    return readContainerImageMetadata(filePath);
#endif
}

QString exposureSummary(const ImageMetadata& meta) {
    QStringList parts;
    if (!meta.exposureTime.isEmpty()) parts << meta.exposureTime;
    if (!meta.fNumber.isEmpty())      parts << meta.fNumber;
    if (!meta.isoSpeed.isEmpty())     parts << QStringLiteral("ISO ") + meta.isoSpeed;
    return parts.join(QStringLiteral(" · "));
}

QString formatExifCaption(const ImageMetadata& meta,
                          const ExifCaptionOptions& opts) {
    if (opts.requireHasExif && !meta.hasExif) return {};
    if (opts.requireCameraModel && meta.cameraModel.isEmpty()) return {};

    QStringList parts;
    if (!meta.cameraModel.isEmpty()) {
        parts << meta.cameraModel;
    } else if (opts.fallbackCameraMake && !meta.cameraMake.isEmpty()) {
        parts << meta.cameraMake;
    }
    if (opts.includeFocalLength && !meta.focalLength.isEmpty()) parts << meta.focalLength;
    if (opts.includeFNumber && !meta.fNumber.isEmpty())          parts << meta.fNumber;
    if (opts.includeExposureTime && !meta.exposureTime.isEmpty()) parts << meta.exposureTime;
    if (opts.includeIso && !meta.isoSpeed.isEmpty())             parts << (QStringLiteral("ISO ") + meta.isoSpeed);
    return parts.join(opts.separator);
}

FrameExifCaptions formatFrameExifCaptions(const ImageMetadata& meta) {
    if (!meta.hasExif) return {};
    ExifCaptionOptions line1Opts;
    line1Opts.requireHasExif = true;
    line1Opts.fallbackCameraMake = true;
    line1Opts.includeFocalLength = false;
    line1Opts.separator = QStringLiteral("  ·  ");

    QStringList line2Parts;
    if (!meta.focalLength.isEmpty()) line2Parts << meta.focalLength;
    if (!meta.lens.isEmpty())        line2Parts << meta.lens;

    return {formatExifCaption(meta, line1Opts),
            line2Parts.join(QStringLiteral("  ·  "))};
}

}  // namespace janus::core
