#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>
#include <QMetaType>
#include <QSet>
#include <QSize>
#include <QString>

namespace janus::core {

// F27:视频缩略图核心(设计 §2-T1/T2)——Windows Shell 缩略图管线
// (`IShellItemImageFactory::GetImage`,与资源管理器同帧同缓存)提取
// **系统代表帧**(Shell 不承诺时间点,非严格首帧),同一 COM 行程经
// `IPropertyStore` 读元数据。零第三方依赖;解码器覆盖面 = 用户系统实况。
//
// 旗标 `SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK`:拿不到真缩略图即
// 失败(不加 THUMBNAILONLY 会把文件类型图标当帧返回且 S_OK,一审 H1;
// fake.mp4 实测 0x8004B200 明确失败,降级矩阵闭合)。
//
// 线程模型:MTA 主路径(官方契约无 STA 要求;调用级 wic::ComCallGuard,
// 对象同线程建/用/放)+ 封送类失败(E_NOINTERFACE/RPC_E_WRONG_THREAD)
// 单次临时 STA 线程重试(个别缺封送注册的第三方处理器兜底,一审 M1)。
// 非 Windows 平台为 stub(恒失败)。

struct VideoMeta {                 // 元数据(旁表/信号/面板共用,字段各带哨兵)
    qint64  durationMs     = -1;   // -1 = 未知
    QSize   dimensions;            // 无效 = 未知
    int     frameRateMilli = 0;    // 千分之一 fps;0 = 未知
    qint64  bitrateBps     = 0;    // 0 = 未知
    bool    valid          = false;   // 属性 store 打开成功
};

struct VideoThumbnail {
    QImage    frame;               // 空 = 提帧失败(meta 仍可能有效)
    VideoMeta meta;
    bool      thumbnailOk = false;
    long      hresult     = 0;     // 失败分类依据(isPermanentFailure)
    // 片1复核中2:封送类失败已做过 STA 重试且仍无帧——消费方(队列)据此
    // 终态化,不再进 60s 冷却循环(HRESULT 本身推断不出「已重试」)。
    bool      staExhausted = false;
};

class JANUS_CORE_API VideoThumbnailer {
public:
    // 线程安全;edgePx 为期望最长边(Shell 语义为不超过该框,原比例)。
    static VideoThumbnail extract(const QString& filePath, int edgePx);

    // 认领扩展名(大写无点)。扫描期仅按此认领,零解码。
    static const QSet<QString>& videoExtensionsUpper();

    // 纯函数:按长边判档(4K/1440p/1080p/720p/480p/其余 "{短边}p");
    // 无效尺寸返回空串。
    static QString resolutionLabel(const QSize& dim);
    // 纯函数:m:ss / h:mm:ss;负值(未知)返回空串。
    static QString formatDuration(qint64 ms);
    // 纯函数(设计 §2-T7 失败分类):终态 = 无处理器/不支持格式
    //(WTS_E_FAILEDEXTRACTION/E_NOTIMPL/ERROR_NOT_SUPPORTED);其余暂态
    //(IO/泛化失败/**提取超时 WTS_E_EXTRACTIONTIMEDOUT**,冷却重试)。
    // hr==0(成功)恒 false。
    static bool isPermanentFailure(long hresult);

    // 纯函数测试缝(片1复核低3:Shell/GDI 不可注入,把可离线穷举的决策
    // 逻辑抽出)——
    // STA 重试分量合并:frame 取成功侧;meta 取任一 valid(primary 优先,
    // 防「首轮 meta 成功被重试覆盖丢失」);两侧均无帧 → staExhausted。
    static VideoThumbnail mergeStaRetry(const VideoThumbnail& primary,
                                        const VideoThumbnail& retry);
    // DIB 32bpp alpha 规范化:全零 → 置 255(RGB32 实义);否则转预乘。
    static QImage normalizeDibAlpha(QImage image);
};

}  // namespace janus::core

Q_DECLARE_METATYPE(janus::core::VideoMeta)   // 信号载荷(queued/QSignalSpy)
