#pragma once

#include <QImage>
#include <QString>
#include <QStringList>
#include <QVector>

// P22 格式转换 / RAW 冲洗引擎：显像参数管线（白平衡/影调/偏好/细节）+
// RAW 全尺寸解码（LibRaw dcraw_process）+ 目标格式编码与体积估算。
// 纯函数无状态，便于单测直接编译。
namespace convert_engine {

// 冲洗参数。除色温（Kelvin，中性 5200）外均为双极 -100..100（细节组 0..100）。
// 初始全中性：develop 应为恒等（除格式规整），对应设计稿"非破坏"语义。
struct DevelopParams {
    double temperature = 5200.0;   // 2000..12000，>5200 视觉更暖
    double tint        = 0.0;      // -100(绿)..100(品红)
    double exposure    = 0.0;
    double contrast    = 0.0;
    double highlights  = 0.0;
    double shadows     = 0.0;
    double whites      = 0.0;
    double blacks      = 0.0;
    double texture     = 0.0;
    double clarity     = 0.0;
    double dehaze      = 0.0;
    double vibrance    = 0.0;
    double saturation  = 0.0;
    double sharpen     = 0.0;      // 0..100
    double lumaNR      = 0.0;      // 0..100 明度降噪
    double chromaNR    = 0.0;      // 0..100 彩色降噪
    bool   monochrome  = false;    // 相机配置=单色

    bool isNeutral() const;
};

// 冲洗预设（设计稿 raw.js PRESETS 逐字段转录，顺序即 chips 顺序）。
struct Preset {
    QString name;
    DevelopParams params;
};
QVector<Preset> builtinPresets();

// 应用冲洗管线；src 为空返回空图。输出 ARGB32。
QImage develop(const QImage& src, const DevelopParams& p);

// RAW 判定（按扩展名，与内核 RawImageSource 同表）与全尺寸解码。
// 解码用相机白平衡 + 8bpc 输出；非 RAW 或解码失败返回空图。
bool   isRawFile(const QString& path);
QImage loadRawFullSize(const QString& path);

// ---- 输出格式 ----
// 设计稿 FMT_BIT：jpg:[8] heic:[8,10] tiff:[8,16] dng:[16]。
QList<int> allowedBitDepths(const QString& fmt);
// 本构建能否编码该格式（jpg/tiff 恒可用；heic 视 Qt 插件；dng 无编码器）。
bool formatWritable(const QString& fmt);

// 色彩空间名（设计稿四选）→ QColorSpace 转换在 encode 内完成。
QStringList colorSpaceNames();   // sRGB / Adobe RGB / Display P3 / ProPhoto RGB

// 编码准备:色彩空间转换 + 位深规整(16f 提升公开供直测)。tiff/16 高位深
// 直通出 RGBX64(真 16-bit,设计 D11);其余降 RGB32。developed 视为 sRGB。
QImage prepareForEncode(const QImage& developed, const QString& fmt,
                        int bitDepth, const QString& colorSpace);

// 编码写盘。fmt：jpg/heic/tiff；bitDepth 8/16（16 仅 tiff）；quality 10..100
// （仅有损格式使用）。colorSpace 为 colorSpaceNames() 之一。
// 成功返回 true；不支持的格式（dng）或空图返回 false，不触碰目标文件。
bool encodeTo(const QString& targetPath, const QImage& developed,
              const QString& fmt, int bitDepth, int quality,
              const QString& colorSpace);

// 体积估算：把预览小图真实编码到内存，按全图像素比外推。
// 返回估算字节数；不支持的格式返回 0。
qint64 estimateBytes(const QImage& preview, qint64 fullPixelCount,
                     const QString& fmt, int bitDepth, int quality);

// 冲洗配方 sidecar（"非破坏冲洗 · 冲洗参数存为附带配方"）：
// <源文件>.janusdev.json 的读写。
QString sidecarPathFor(const QString& sourcePath);
bool    saveSidecar(const QString& sourcePath, const DevelopParams& p);
bool    loadSidecar(const QString& sourcePath, DevelopParams* out);

}  // namespace convert_engine
