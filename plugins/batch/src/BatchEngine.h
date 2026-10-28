#pragma once

#include "janus/plugin/IAutoEnhanceService.h"
#include "janus/plugin/IFilterService.h"
#include "janus/plugin/IFrameService.h"
#include "janus/plugin/IMattingService.h"
#include "janus/plugin/IResizeService.h"
#include "janus/plugin/IWatermarkService.h"

#include <QDate>
#include <QDateTime>
#include <QImage>
#include <QList>
#include <QVariantMap>
#include <QSize>
#include <QString>
#include <QVector>

#include <atomic>

// P20 批处理引擎：流水线步骤（复用既有插件服务）+ 命名模板 + 冲突策略 +
// 输出编码。纯函数/值类型，UI 与执行调度在 BatchDialog/BatchRunner。
namespace batch_engine {

// 步骤类型（设计稿流水线默认 3 步 + 添加操作菜单；"调色预设"落地为
// IFilterService 内置滤镜——P13 调色未导出服务；"马赛克遮挡"因人脸检测
// 依赖 OpenCV(仅 Release) 且 mosaic 未导出服务而不做，记遗留）。
enum class StepType {
    Resize,        // 调整尺寸：长边 N px · 不放大
    ColorPreset,   // 调色预设：内置滤镜名 + 强度
    Watermark,     // 添加水印：文字 · 右下 · 不透明度
    CropRatio,     // 裁剪比例：统一裁切 W:H · 居中
    Frame,         // 添加边框：白色 N% 描边 (+ EXIF 铭牌)
    AutoEnhance,   // 自动增强：一键对比度/白平衡
    RemoveBackground, // 抠图：边缘自动取样并输出透明背景
    RotateExif,    // 旋转/拉直：按 EXIF 方向自动校正
    Filter,        // 套用滤镜：滤镜名 + 强度
};

struct Step {
    StepType type = StepType::Resize;
    bool enabled = true;
    // 各类型使用其参数子集（默认值取设计稿操作卡摘要）。
    int     longEdge = 2048;                       // Resize
    bool    noUpscale = true;                      // Resize
    QString presetName;                            // ColorPreset / Filter
    double  strength = 0.7;                        // ColorPreset / Filter
    QString wmText = QStringLiteral("© Studio Janus");   // Watermark
    double  wmOpacity = 0.36;                      // Watermark（右下）
    double  cropW = 3.0, cropH = 2.0;              // CropRatio（居中）
    double  framePercent = 0.04;                   // Frame（白 4% 描边）
    bool    frameExifCaption = true;               // Frame：EXIF 铭牌
    int     mattingTolerance = 36;                 // RemoveBackground
    int     mattingFeatherRadius = 2;              // RemoveBackground
    bool    mattingDecontaminateEdges = true;      // RemoveBackground
};

QString stepTitle(StepType type);
// 操作卡摘要行（设计稿文案形态，如 "长边 2048 px · Lanczos · 不放大"）。
QString stepSummary(const Step& step);

// 流水线可用的跨插件服务（空指针=该步骤降级：Resize 退 Qt 平滑缩放，
// 其余原样跳过）。
struct Services {
    const janus::plugin::IResizeService*      resize    = nullptr;
    const janus::plugin::IFilterService*      filter    = nullptr;
    const janus::plugin::IWatermarkService*   watermark = nullptr;
    const janus::plugin::IFrameService*       frame     = nullptr;
    const janus::plugin::IAutoEnhanceService* enhance   = nullptr;
    const janus::plugin::IMattingService*     matting   = nullptr;
};

// 依序应用全部启用步骤。exifOrientation：EXIF 1..8（RotateExif 用，0/1 不动）；
// exifCaption：Frame 步骤铭牌文案（frameExifCaption 时使用）。
QImage applyPipeline(const QImage& src, const QVector<Step>& steps,
                     const Services& svc, int exifOrientation,
                     const QString& exifCaption,
                     const std::atomic_bool* cancel = nullptr);

// 命名模板令牌：{name} {seq} {date} {wxh} {preset}。seq 两位补零起步。
QString renderName(const QString& tmpl, const QString& baseName, int seq,
                   const QDate& date, const QSize& size,
                   const QString& presetName);

// 同名冲突策略（设计稿三段：覆盖 / 跳过 / 自动改名）。
enum class Conflict { Overwrite, Skip, AutoRename };
// 返回可写路径；Skip 且已存在返回空串；AutoRename 追加 _2/_3…。
QString resolveConflict(const QString& path, Conflict policy);

struct OutputSpec {
    QString  dir;
    QString  nameTemplate = QStringLiteral("{name}");
    QString  format = QStringLiteral("jpg");   // jpg/png/webp/avif
    int      quality = 86;                     // png 无损忽略
    Conflict conflict = Conflict::AutoRename;
    bool     keepExif = true;    // 仅 JPG：SafeSaver 拍摄参数白名单回填
    bool     toSrgb = false;     // 写盘前转换至 sRGB
    bool     openWhenDone = true;
};

// 本构建能否编码该格式（jpg/png 恒可用；webp/avif 视 Qt 插件）。
bool outputFormatWritable(const QString& format);

// 写出一张：命名模板 → 冲突解析 → 编码（JPG+keepExif 走 SafeSaver 白名单，
// 其余 QSaveFile 原子写）。返回实际写出路径；跳过返回空串且 *skipped=true；
// 失败返回空串且 *skipped=false。
// note（可空)回传真实结果说明——SafeSaver KeepShooting 对无 EXIF 源
// 退化为全擦除时按其约定提示。
QString writeOutput(const QImage& img, const QString& sourcePath,
                    const OutputSpec& spec, int seq, const QString& presetName,
                    bool* skipped, QString* note = nullptr);

// B9-T1 流水线预设:步骤 + 输出设置(不含输出文件夹,换一批图常换位置)。同名再存
// 版本号 +1;存在配置 plugins/batch/presets 里(QVariantList of map)。
struct PipelinePreset {
    QString       name;
    int           version = 1;
    QDateTime     updated;
    int           lastUsedCount = 0;   // 上次用于多少张(0 = 还没用过)
    QVector<Step> steps;
    OutputSpec    output;
};
QVariantMap presetToMap(const PipelinePreset& preset);
PipelinePreset presetFromMap(const QVariantMap& map);

// 当前可用的服务下跑不了的步骤(下标)。缩放 / 裁剪 / 按 EXIF 旋转不依赖插件,总能跑;
// 其余步骤缺了对应插件会被原样跳过,载入预设时要标出来。
QList<int> unavailableSteps(const QVector<Step>& steps, const Services& svc);

// B9-T2 任务日志:开跑时写下流水线、输出设置和每张图开跑时的大小 / 修改时间,每做完
// 一张更新一次;正常结束或用户取消时删除。下次打开批处理时它还在,说明上次是被中断的
// (崩溃、重启、强退),据此提出恢复。
enum class JournalState { Pending = 0, Done = 1, Skipped = 2, Failed = 3 };
struct JournalItem {
    QString      path;
    qint64       size = -1;
    QDateTime    modified;
    JournalState state = JournalState::Pending;
    QString      output;   // 成功时写出的文件
};
struct RunJournal {
    QDateTime     started;
    QDateTime     updated;
    QString       presetName;
    int           presetVersion = 0;
    QVector<Step> steps;
    OutputSpec    output;   // 含输出文件夹
    bool          keepSubdirs = false;
    QVector<JournalItem> items;
};
QByteArray journalToJson(const RunJournal& journal);
bool journalFromJson(const QByteArray& json, RunJournal* out);   // 读不懂返回 false

// 恢复前核对:成功过的图如果源文件在中断后改过、或输出被删了,要重做。
struct RecoveryPlan {
    int done = 0, skipped = 0, failed = 0, pending = 0;
    QStringList modified;         // 源文件变过的(只列成功过的)
    QStringList outputsMissing;   // 输出文件没了的(成功过的)
    QStringList remaining;        // 「继续」:未处理 + 改过的 + 输出没了的
    QStringList failedPaths;      // 「只重试失败的」
    QStringList all;              // 「全部重新开始」
};
RecoveryPlan planRecovery(const RunJournal& journal);

}  // namespace batch_engine
