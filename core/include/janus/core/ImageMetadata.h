#pragma once

#include "janus/core/janus_core_export.h"

#include <QList>
#include <QString>
#include <QtGlobal>

namespace janus::core {

// EXIF 条目的展示分组（P07 属性面板：基本 / 相机 / 镜头 / GPS / 杂项）。
// 由 IFD 推导：IFD0→Basic，EXIF IFD→Camera（镜头相关 tag 归 Lens），
// GPS IFD→Gps，其余（缩略图 IFD / 互操作 IFD）→Misc。
enum class ExifGroup { Basic, Camera, Lens, Gps, Misc };

// 单条 EXIF 条目：分组 + 原始 tag 号（跨 IFD 不唯一，仅供同组内识别）+ 可读键值。
struct ExifEntryInfo {
    ExifGroup group = ExifGroup::Misc;
    quint16   tag   = 0;
    QString   key;
    QString   value;
};

// 解析自图像文件的只读 EXIF 元数据快照。按文件路径独立解析（libexif
// exif_data_new_from_file），与解码用哪个 ImageSource 无关，因此不触及
// IImageStream / IDocumentSession 的 ABI。库缺失或文件无 EXIF 时优雅降级
// （hasExif=false，all 为空），调用方据此显示"无 EXIF 信息"。
struct JANUS_CORE_API ImageMetadata {
    bool    hasExif = false;
    QString cameraMake;
    QString cameraModel;
    QString lens;
    QString dateTimeOriginal;            // "YYYY:MM:DD HH:MM:SS"
    QString exposureTime;                // 如 "1/200 sec"
    QString fNumber;                     // 如 "f/2.8"
    QString focalLength;                 // 如 "50.0 mm"
    QString isoSpeed;
    int     orientation = 0;             // EXIF 1..8，0 表示无该标签
    QString gpsLatitude;
    QString gpsLongitude;

    // 完整条目列表（含分组信息），供属性对话框分组展开显示。
    QList<ExifEntryInfo> all;

    bool isEmpty() const noexcept { return !hasExif && all.isEmpty(); }
};

// 读取给定文件的 EXIF 元数据。永不抛出；失败/无库返回空快照。
JANUS_CORE_API ImageMetadata readImageMetadata(const QString& filePath);

// 曝光摘要："快门 · 光圈 · ISO xxx"，按存在性拼接；全空返回空串。
// HUD 曝光行与幻灯片信息层共用（设计 P06 / 幻灯片顶栏 EXIF 行）。
JANUS_CORE_API QString exposureSummary(const ImageMetadata& meta);

struct JANUS_CORE_API ExifCaptionOptions {
    bool requireHasExif = true;
    bool requireCameraModel = false;
    bool fallbackCameraMake = true;
    bool includeFocalLength = false;
    bool includeFNumber = true;
    bool includeExposureTime = true;
    bool includeIso = true;
    QString separator = QStringLiteral(" · ");
};

struct JANUS_CORE_API FrameExifCaptions {
    QString line1;
    QString line2;
};

JANUS_CORE_API QString formatExifCaption(const ImageMetadata& meta,
                                         const ExifCaptionOptions& opts = {});
JANUS_CORE_API FrameExifCaptions formatFrameExifCaptions(const ImageMetadata& meta);

}  // namespace janus::core
