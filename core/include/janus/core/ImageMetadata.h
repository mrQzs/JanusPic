#pragma once

#include "janus/core/janus_core_export.h"

#include <QList>
#include <QPair>
#include <QString>

namespace janus::core {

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

    // 完整键值对（标签名 -> 可读值），供属性对话框展开显示。
    QList<QPair<QString, QString>> all;

    bool isEmpty() const noexcept { return !hasExif && all.isEmpty(); }
};

// 读取给定文件的 EXIF 元数据。永不抛出；失败/无库返回空快照。
JANUS_CORE_API ImageMetadata readImageMetadata(const QString& filePath);

}  // namespace janus::core
