#pragma once

#include "janus/core/DecodePolicy.h"
#include "janus/core/IImageSource.h"

#include <QImage>

namespace janus::core {

// F20(规划P36):JPEG XL 解码源(libjxl v0.12.0 五库静态编入
// janus-core,部署零增量;设计 docs/design/F20-jxl-decode.md,六轮
// Codex 审定稿)。
// - 认领是编译期能力:libjxl 编入 ⇔ 全部 JXL 可解(与 HEIF 的运行时
//   探针不同,设计 §2.4);未编入则本源不注册,旧 3rdparty 自然降级;
// - 色彩语义唯一锚 = TARGET_DATA profile(ICC 优先,encoded 回退判据,
//   设计 §3.3);不接 libjxl CMS,灰度例外路径由 Qt CMS 承担;
// - 动画 JXL 仅静态首帧(frameCount()==1,F18 管线扩展另议);
// - 像素门禁按 20Bpp 峰值与常驻压缩字节共用 1GiB 预算。

// R1/T4.2 同口径:解码大分配点之前按容器声明尺寸拦截。JXL 的
// xsize/ysize 是 32 位无符号(与 HEIF 的 int 域不同),参数域如实取
// quint32,内部提升 qint64:先每维 ≤1e6(蕴含可无损转 Qt int,且两维
// 通过后乘积 ≤1e12 远离溢出),再查像素总量(设计 §3.1)。
inline constexpr qint64 kMaxJxlPixels = maxPixelsForDecodeCost(20);
inline constexpr bool jxlWithinPixelLimit(quint32 w, quint32 h,
                                          qint64 encodedBytes = 0) {
    const qint64 lw = qint64(w), lh = qint64(h);
    return lw > 0 && lh > 0 && lw <= 1'000'000 && lh <= 1'000'000 &&
           encodedBytes >= 0 &&
           lw * lh <= maxPixelsForDecodeCost(20, encodedBytes);
}

// 认领纯函数(设计 §3.1;测试缝,先例 heifAcceptsMagic 系)。魔数两
// 形态:裸码流 FF 0A;ISOBMFF 容器 12 字节签名盒
// 00 00 00 0C "JXL " 0D 0A 87 0A。自写判据不依赖链接即可单测,语义
// 与 JxlSignatureCheck 对 64 字节读头等价。
JANUS_CORE_API bool jxlAcceptsExtension(const QString& ext);
JANUS_CORE_API bool jxlAcceptsMagic(const QByteArray& magic);
JANUS_CORE_API QStringList jxlSupportedExtensions();

// 设计 §3.2:事件循环穷尽状态机——转移判定为纯函数,生产薄壳只执行
// action 副作用并原样携带 next 状态,漏更新在构造上不可能;非法序列
// (SUCCESS-before-FULL_IMAGE、FULL_IMAGE-before-buffer、重复索要缓冲、
// CloseInput 后 NEED_MORE_INPUT、未知状态)一律 Fail。
// decoderStatus 取 JxlDecoderStatus 的整数值(头文件不引 libjxl,
// 测试侧自含 <jxl/decode.h> 传真实枚举)。
enum class JxlLoopAction { Continue, SetBuffer, Done, Fail };
struct JxlLoopState {
    bool basicInfoSeen   = false;
    bool outputBufferSet = false;
    bool fullImageSeen   = false;
};
struct JxlLoopStep {
    JxlLoopAction action;
    JxlLoopState  next;
};
JANUS_CORE_API JxlLoopStep jxlLoopStep(int decoderStatus, bool inputClosed, JxlLoopState s);

// 设计 §3.3:输出格式选择纯函数——alpha 是独立 extra channel,位深/
// 浮点维度与颜色通道无关,deep 判据四条件或;灰+α 无对应 QImage 格式,
// 走 2 通道中转缓冲(GrayAlphaIntermediate),其余直写 QImage::bits()。
enum class JxlOutputRoute { DirectQImage, GrayAlphaIntermediate };
struct JxlOutputPlan {
    JxlOutputRoute route;
    bool           sixteenBit;   // 生产映射 JXL_TYPE_UINT8/UINT16
    quint32        numChannels;  // 1/2(灰) 4(彩;无α时 libjxl 补不透明)
    QImage::Format format;       // 最终 QImage 格式(中转路=扩展后格式)
};
JANUS_CORE_API JxlOutputPlan jxlSelectOutputPlan(quint32 colorBits, quint32 colorExponentBits,
                                  quint32 numColorChannels, quint32 alphaBits,
                                  quint32 alphaExponentBits,
                                  bool alphaPremultiplied);

// 设计 §3.3 灰度三支契约的决策纯函数(五轮审中级项:支2/支3 失败分流
// 须有 TDD 锁,真实样张只能命中支1):
// - iccUsable(TARGET_DATA ICC 取得且 fromIccProfile 有效)→ UseIcc;
// - 否则 encoded profile(显式 TARGET_DATA)表明 sRGB-gray 等价 →
//   ContinueUntagged(=sRGB 消费,自洽);
// - 其余 → Fail(非 sRGB 灰无 ICC 则转换无从谈起,静默降级即误读;
//   实际触发面≈0,libjxl 对 enum 灰空间恒能合成 ICC)。
enum class JxlGrayEncoded { SrgbGray, NonSrgb, Unavailable };
enum class JxlGrayColorOutcome { UseIcc, ContinueUntagged, Fail };
JANUS_CORE_API JxlGrayColorOutcome jxlGrayColorDecision(bool iccUsable, JxlGrayEncoded encoded);

class JANUS_CORE_API JxlImageSource final : public IImageSource {
public:
    bool        canHandle(const QByteArray& magic, const QString& filePath) const override;
    std::unique_ptr<IImageStream> open(const QString& filePath) override;
    QStringList supportedExtensions() const override;
    int         priority() const override { return 20; }
    QString     name() const override { return QStringLiteral("JxlImageSource"); }
};

}  // namespace janus::core
