#include "JxlImageSource.h"

#include "janus/base/ThreadPoolTuning.h"

#include <jxl/decode.h>
#include <jxl/thread_parallel_runner.h>

#include <QColorSpace>
#include <QFile>
#include <QFileInfo>

#include <cstring>
#include <memory>
#include <new>
#include <vector>

namespace janus::core {

// ---- 认领纯函数(设计 §3.1) ------------------------------------------

bool jxlAcceptsExtension(const QString& ext) {
    return ext == QStringLiteral("jxl");
}

// 魔数两形态:裸码流前缀 FF 0A;容器 12 字节签名盒(全网唯一序列)。
// 裸码流与 JPEG(FF D8)无冲突;容器首盒为签名盒(ftyp 在偏移 12),
// WIC 的 ISOBMFF 嗅探只看偏移 4,故不与兜底链抢认(设计 §1)。
bool jxlAcceptsMagic(const QByteArray& magic) {
    if (magic.size() >= 2 && quint8(magic[0]) == 0xFF &&
        quint8(magic[1]) == 0x0A)
        return true;
    static constexpr unsigned char kContainerBox[12] = {
        0x00, 0x00, 0x00, 0x0C, 'J', 'X', 'L', ' ', 0x0D, 0x0A, 0x87, 0x0A};
    return magic.size() >= 12 &&
           std::memcmp(magic.constData(), kContainerBox, 12) == 0;
}

QStringList jxlSupportedExtensions() {
    return {QStringLiteral("jxl")};
}

// ---- 事件循环状态机(设计 §3.2 状态表,穷尽) --------------------------

JxlLoopStep jxlLoopStep(int decoderStatus, bool inputClosed, JxlLoopState s) {
    switch (decoderStatus) {
        case JXL_DEC_BASIC_INFO:
            if (s.basicInfoSeen) return {JxlLoopAction::Fail, s};  // 重复=异常
            s.basicInfoSeen = true;
            return {JxlLoopAction::Continue, s};
        case JXL_DEC_COLOR_ENCODING:
            if (!s.basicInfoSeen) return {JxlLoopAction::Fail, s};
            return {JxlLoopAction::Continue, s};
        case JXL_DEC_NEED_IMAGE_OUT_BUFFER:
            // 未见 BASIC_INFO 或重复索要(此前 SetImageOutBuffer 失败被
            // 硬检查兜住,不会走到这;重复即协议异常)→ Fail。
            if (!s.basicInfoSeen || s.outputBufferSet)
                return {JxlLoopAction::Fail, s};
            s.outputBufferSet = true;
            return {JxlLoopAction::SetBuffer, s};
        case JXL_DEC_FULL_IMAGE:
            // 无缓冲的「完成」是非法转移(设计 §3.2)。
            if (!s.outputBufferSet) return {JxlLoopAction::Fail, s};
            s.fullImageSeen = true;
            return {JxlLoopAction::Done, s};
        case JXL_DEC_SUCCESS:
            // 首帧即 Done,正常路径不该走到;未见 FULL_IMAGE 的 SUCCESS
            // =「无帧成功」假绿,Fail(理论不可达仍单测锁定)。
            return {s.fullImageSeen ? JxlLoopAction::Done : JxlLoopAction::Fail,
                    s};
        case JXL_DEC_NEED_MORE_INPUT:
            // 输入已一次性喂入并 CloseInput → 即截断文件(防误判成
            // 死循环/假成功);未闭合时属正常续喂(本壳不用,契约完整)。
            return {inputClosed ? JxlLoopAction::Fail : JxlLoopAction::Continue,
                    s};
        case JXL_DEC_ERROR:
        default:
            return {JxlLoopAction::Fail, s};  // 未知状态一律失败,不白名单放行
    }
}

// ---- 输出格式选择(设计 §3.3;alpha 位深/浮点独立于颜色通道) ----------

JxlOutputPlan jxlSelectOutputPlan(quint32 colorBits, quint32 colorExponentBits,
                                  quint32 numColorChannels, quint32 alphaBits,
                                  quint32 alphaExponentBits,
                                  bool alphaPremultiplied) {
    const bool deep = colorBits > 8 || colorExponentBits > 0 || alphaBits > 8 ||
                      alphaExponentBits > 0;
    const bool hasAlpha = alphaBits > 0;
    if (numColorChannels == 1) {
        if (!hasAlpha)
            return {JxlOutputRoute::DirectQImage, deep, 1,
                    deep ? QImage::Format_Grayscale16 : QImage::Format_Grayscale8};
        // Qt 无灰+α 格式:2 通道中转,FULL_IMAGE 后扩 RGBA(G,G,G,A)。
        const QImage::Format f =
            deep ? (alphaPremultiplied ? QImage::Format_RGBA64_Premultiplied
                                       : QImage::Format_RGBA64)
                 : (alphaPremultiplied ? QImage::Format_RGBA8888_Premultiplied
                                       : QImage::Format_RGBA8888);
        return {JxlOutputRoute::GrayAlphaIntermediate, deep, 2, f};
    }
    // 彩色恒请求 4 通道(无 α 时 libjxl 补满量程不透明,冒烟实证);
    // 浮点样本经 UINT8/16 输出由 libjxl 钳位(HDR>1.0 截幅灰区,README)。
    const QImage::Format f =
        deep ? (hasAlpha && alphaPremultiplied ? QImage::Format_RGBA64_Premultiplied
                                               : QImage::Format_RGBA64)
             : (hasAlpha && alphaPremultiplied
                    ? QImage::Format_RGBA8888_Premultiplied
                    : QImage::Format_RGBA8888);
    return {JxlOutputRoute::DirectQImage, deep, 4, f};
}

// ---- 灰度三支契约决策(设计 §3.3;五轮审中级项) ------------------------

JxlGrayColorOutcome jxlGrayColorDecision(bool iccUsable, JxlGrayEncoded encoded) {
    if (iccUsable) return JxlGrayColorOutcome::UseIcc;
    if (encoded == JxlGrayEncoded::SrgbGray)
        return JxlGrayColorOutcome::ContinueUntagged;
    return JxlGrayColorOutcome::Fail;
}

namespace {

// RAII:libjxl C 句柄(异常/早退路径不泄漏;先例 HeifImageSource)。
struct DecDeleter {
    void operator()(JxlDecoder* p) const { JxlDecoderDestroy(p); }
};
using DecPtr = std::unique_ptr<JxlDecoder, DecDeleter>;
struct RunnerDeleter {
    void operator()(void* p) const { JxlThreadParallelRunnerDestroy(p); }
};
using RunnerPtr = std::unique_ptr<void, RunnerDeleter>;

constexpr size_t kMaxIccBytes = 16u * 1024 * 1024;  // HEIF 同口径

int runnerThreads() {
    return janus::base::nestedWorkerLimit();
}

// open 探针:只订阅 BASIC_INFO(尺寸/门禁/通道形态),不触像素分配。
bool probeBasicInfo(const QByteArray& bytes, JxlBasicInfo* out) {
    DecPtr dec(JxlDecoderCreate(nullptr));
    if (!dec) return false;
    if (JxlDecoderSubscribeEvents(dec.get(), JXL_DEC_BASIC_INFO) !=
        JXL_DEC_SUCCESS)
        return false;
    if (JxlDecoderSetInput(dec.get(),
                           reinterpret_cast<const uint8_t*>(bytes.constData()),
                           size_t(bytes.size())) != JXL_DEC_SUCCESS)
        return false;
    JxlDecoderCloseInput(dec.get());
    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.get());
        if (st == JXL_DEC_BASIC_INFO)
            return JxlDecoderGetBasicInfo(dec.get(), out) == JXL_DEC_SUCCESS;
        if (st != JXL_DEC_NEED_MORE_INPUT) return false;  // 截断/损坏/ERROR
        return false;  // 输入已闭,NEED_MORE_INPUT 即截断
    }
}

// TARGET_DATA encoded profile 分类(灰度三支契约的支2 判据;设计 §3.3
// 显式 DATA target,防误用 ORIGINAL)。
JxlGrayEncoded classifyEncodedGray(JxlDecoder* dec) {
    JxlColorEncoding enc;
#if JPEGXL_NUMERIC_VERSION < JPEGXL_COMPUTE_NUMERIC_VERSION(0, 9, 0)
    if (JxlDecoderGetColorAsEncodedProfile(dec, nullptr,
                                           JXL_COLOR_PROFILE_TARGET_DATA,
                                           &enc) != JXL_DEC_SUCCESS)
#else
    if (JxlDecoderGetColorAsEncodedProfile(dec, JXL_COLOR_PROFILE_TARGET_DATA,
                                           &enc) != JXL_DEC_SUCCESS)
#endif
        return JxlGrayEncoded::Unavailable;
    // 实现审(中2):白点是独立维度,Gray+sRGB transfer 不必然 D65——
    // 等价判定三条件齐全才算(非 D65 走 NonSrgb → UseIcc 转换或支3)。
    if (enc.color_space == JXL_COLOR_SPACE_GRAY &&
        enc.transfer_function == JXL_TRANSFER_FUNCTION_SRGB &&
        enc.white_point == JXL_WHITE_POINT_D65)
        return JxlGrayEncoded::SrgbGray;
    return JxlGrayEncoded::NonSrgb;
}

// COLOR_ENCODING 事件的非致命采集:TARGET_DATA ICC(≤16MB 钳,失败=
// 空;设计 §3.2 两分规则的非致命面)。
QByteArray readTargetDataIcc(JxlDecoder* dec) {
    size_t len = 0;
#if JPEGXL_NUMERIC_VERSION < JPEGXL_COMPUTE_NUMERIC_VERSION(0, 9, 0)
    if (JxlDecoderGetICCProfileSize(dec, nullptr, JXL_COLOR_PROFILE_TARGET_DATA,
                                    &len) != JXL_DEC_SUCCESS ||
        len == 0 || len > kMaxIccBytes)
        return {};
    QByteArray buf(int(len), Qt::Uninitialized);
    if (JxlDecoderGetColorAsICCProfile(dec, nullptr,
                                       JXL_COLOR_PROFILE_TARGET_DATA,
                                       reinterpret_cast<uint8_t*>(buf.data()),
                                       len) != JXL_DEC_SUCCESS)
        return {};
#else
    if (JxlDecoderGetICCProfileSize(dec, JXL_COLOR_PROFILE_TARGET_DATA, &len) !=
            JXL_DEC_SUCCESS ||
        len == 0 || len > kMaxIccBytes)
        return {};
    QByteArray buf(int(len), Qt::Uninitialized);
    if (JxlDecoderGetColorAsICCProfile(dec, JXL_COLOR_PROFILE_TARGET_DATA,
                                       reinterpret_cast<uint8_t*>(buf.data()),
                                       len) != JXL_DEC_SUCCESS)
        return {};
#endif
    return buf;
}

// 灰 QColorSpace 是否 sRGB 等价(等价则免转换免贴,=默认消费语义)。
// 实现审(中2):transfer 之外补白点 D65 判据(0.3127,0.3290 容差);
// 非 D65 走转换路(中性灰在相对比色意图下≈恒等,契约洁净优先)。
bool isSrgbEquivalentGray(const QColorSpace& cs) {
    if (cs.transferFunction() != QColorSpace::TransferFunction::SRgb)
        return false;
    const QPointF wp = cs.whitePoint();
    return qAbs(wp.x() - 0.3127) < 0.005 && qAbs(wp.y() - 0.3290) < 0.005;
}

// 灰+α 中转 → RGBA 交付(设计 §3.3 ⑬⑲):
// - 预乘源先去预乘(α=0 → 灰=0),以直α语义走灰度域;
// - 需要转换(非 sRGB 灰)时:Grayscale QImage + Gray ICC →
//   convertedToColorSpace(sRGB),Qt CMS 承担;
// - 合回 α 成直α RGBA,预乘源最后 convertToFormat(_Premultiplied)
//   重预乘——「去预乘→转换→重预乘」顺序钉死。
QImage expandGrayAlpha(const std::vector<uint8_t>& inter, int w, int h,
                       size_t stride, const JxlOutputPlan& plan,
                       bool premultiplied, const QColorSpace& grayCs,
                       bool convertToSrgb) {
    const bool deep = plan.sixteenBit;
    QImage gray(w, h, deep ? QImage::Format_Grayscale16
                           : QImage::Format_Grayscale8);
    if (gray.isNull()) return {};   // 分配失败先退,再碰会抛的容器
    std::vector<quint16> alpha(size_t(w) * size_t(h));
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = inter.data() + size_t(y) * stride;
        if (deep) {
            const auto* in = reinterpret_cast<const quint16*>(row);
            auto* g = reinterpret_cast<quint16*>(gray.scanLine(y));
            for (int x = 0; x < w; ++x) {
                quint32 gv = in[size_t(x) * 2];
                const quint16 av = in[size_t(x) * 2 + 1];
                if (premultiplied)
                    gv = av == 0 ? 0u
                                 : qMin(65535u, (gv * 65535u + av / 2) / av);
                g[x] = quint16(gv);
                alpha[size_t(y) * w + x] = av;
            }
        } else {
            auto* g = gray.scanLine(y);
            for (int x = 0; x < w; ++x) {
                quint32 gv = row[size_t(x) * 2];
                const quint8 av = row[size_t(x) * 2 + 1];
                if (premultiplied)
                    gv = av == 0 ? 0u : qMin(255u, (gv * 255u + av / 2) / av);
                g[x] = quint8(gv);
                alpha[size_t(y) * w + x] = av;
            }
        }
    }
    if (convertToSrgb) {
        gray.setColorSpace(grayCs);
        // 防御:模型不匹配(非 Gray 模型 ICC 贴灰度格式)时 Qt 拒贴,
        // 无源空间则转换无从谈起——按三支契约支3 错误态,不静默。
        if (!gray.colorSpace().isValid()) return {};
        gray = gray.convertedToColorSpace(QColorSpace(QColorSpace::SRgb));
        if (gray.isNull()) return {};
    }
    // 统一经直α RGBA 组装;Gray 标签不得随扩展外带(Qt 契约:Gray 模型
    // 仅限灰度格式)——convertToFormat 会携带色彩空间,显式清空。
    QImage rgba = gray.convertToFormat(deep ? QImage::Format_RGBA64
                                            : QImage::Format_RGBA8888);
    if (rgba.isNull()) return {};
    rgba.setColorSpace(QColorSpace());
    for (int y = 0; y < h; ++y) {
        if (deep) {
            auto* px = reinterpret_cast<quint16*>(rgba.scanLine(y));
            for (int x = 0; x < w; ++x)
                px[size_t(x) * 4 + 3] = alpha[size_t(y) * w + x];
        } else {
            auto* px = rgba.scanLine(y);
            for (int x = 0; x < w; ++x)
                px[size_t(x) * 4 + 3] = quint8(alpha[size_t(y) * w + x]);
        }
    }
    if (premultiplied) {
        rgba = rgba.convertToFormat(deep ? QImage::Format_RGBA64_Premultiplied
                                         : QImage::Format_RGBA8888_Premultiplied);
    }
    return rgba;
}

// 全解:事件循环薄壳——只执行 jxlLoopStep 返回的 action 副作用并携带
// next 状态(设计 §3.2);解码数据链 API 非 SUCCESS 一律错误路径。
QImage decodeFirstFrame(const QByteArray& bytes) {
    DecPtr dec(JxlDecoderCreate(nullptr));
    if (!dec) return {};
    RunnerPtr runner(JxlThreadParallelRunnerCreate(nullptr, runnerThreads()));
    if (!runner) return {};
    if (JxlDecoderSetParallelRunner(dec.get(), JxlThreadParallelRunner,
                                    runner.get()) != JXL_DEC_SUCCESS)
        return {};
    if (JxlDecoderSubscribeEvents(dec.get(),
                                  JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING |
                                      JXL_DEC_FULL_IMAGE) != JXL_DEC_SUCCESS)
        return {};
    if (JxlDecoderSetInput(dec.get(),
                           reinterpret_cast<const uint8_t*>(bytes.constData()),
                           size_t(bytes.size())) != JXL_DEC_SUCCESS)
        return {};
    JxlDecoderCloseInput(dec.get());

    JxlBasicInfo info{};
    JxlOutputPlan plan{};
    QImage img;
    std::vector<uint8_t> inter;   // GrayAlphaIntermediate 中转
    size_t interStride = 0;
    QColorSpace cs;
    // 灰度未收到 COLOR_ENCODING 即无语义可判——契约默认支3(Fail);
    // 彩色不受此值影响(实现审中3:决策在 COLOR_ENCODING 时点完成)。
    JxlGrayColorOutcome grayOutcome = JxlGrayColorOutcome::Fail;
    JxlLoopState state;
    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.get());
        const JxlLoopStep step = jxlLoopStep(int(st), /*inputClosed=*/true, state);
        state = step.next;
        if (step.action == JxlLoopAction::Fail) return {};
        if (step.action == JxlLoopAction::Done) break;
        if (step.action == JxlLoopAction::Continue) {
            if (st == JXL_DEC_BASIC_INFO) {
                if (JxlDecoderGetBasicInfo(dec.get(), &info) != JXL_DEC_SUCCESS)
                    return {};
                // 大分配点前的像素门禁(open 已拦,防绕 open 的调用面)。
                if (!jxlWithinPixelLimit(info.xsize, info.ysize, bytes.size()))
                    return {};
                plan = jxlSelectOutputPlan(
                    info.bits_per_sample, info.exponent_bits_per_sample,
                    info.num_color_channels, info.alpha_bits,
                    info.alpha_exponent_bits, info.alpha_premultiplied != 0);
            } else if (st == JXL_DEC_COLOR_ENCODING) {
                const QByteArray icc = readTargetDataIcc(dec.get());  // 非致命面
                cs = icc.isEmpty() ? QColorSpace()
                                   : QColorSpace::fromIccProfile(icc);
                if (info.num_color_channels == 1) {
                    // 实现审(中3):三支决策在此时点完成——「ICC 失败
                    // 后才查 encoded」的次序落实,且支3 必然失败**早退**,
                    // 不再分配输出缓冲、不整帧解码。
                    const JxlGrayEncoded encodedGray =
                        cs.isValid() ? JxlGrayEncoded::Unavailable
                                     : classifyEncodedGray(dec.get());
                    grayOutcome = jxlGrayColorDecision(cs.isValid(), encodedGray);
                    if (grayOutcome == JxlGrayColorOutcome::Fail) return {};
                }
            }
            continue;
        }
        // SetBuffer:按 route 分配输出缓冲(设计 §3.3)。align=4 与
        // QImage 扫描线 4 字节对齐同约;libjxl 的 ImageOutBufferSize
        // **末行不补齐**(need = stride*(h-1)+行净字节),QImage 恒补齐
        // ——需求量与整 stride 缓冲以区间校验,不做相等断言。
        const JxlPixelFormat fmt{plan.numChannels,
                                 plan.sixteenBit ? JXL_TYPE_UINT16
                                                 : JXL_TYPE_UINT8,
                                 JXL_NATIVE_ENDIAN, /*align=*/4};
        size_t need = 0;
        if (JxlDecoderImageOutBufferSize(dec.get(), &fmt, &need) !=
            JXL_DEC_SUCCESS)
            return {};
        const size_t rowBytes = size_t(info.xsize) * plan.numChannels *
                                (plan.sixteenBit ? 2 : 1);
        const size_t stride = (rowBytes + 3) & ~size_t(3);
        const size_t full = stride * info.ysize;
        if (need > full || need < full - stride + rowBytes) return {};
        if (plan.route == JxlOutputRoute::DirectQImage) {
            // 直接按最终格式建图直写:预乘格式与直α 字节布局相同,
            // libjxl 写入的即预乘语义,convertToFormat 反而会做换算。
            img = QImage(int(info.xsize), int(info.ysize), plan.format);
            if (img.isNull() || size_t(img.bytesPerLine()) != stride ||
                size_t(img.sizeInBytes()) < need)
                return {};
            if (JxlDecoderSetImageOutBuffer(dec.get(), &fmt, img.bits(),
                                            size_t(img.sizeInBytes())) !=
                JXL_DEC_SUCCESS)
                return {};
        } else {
            inter.resize(full);
            interStride = stride;
            if (JxlDecoderSetImageOutBuffer(dec.get(), &fmt, inter.data(),
                                            full) != JXL_DEC_SUCCESS)
                return {};
        }
    }

    const int w = int(info.xsize), h = int(info.ysize);

    if (info.num_color_channels != 1) {
        // 彩色路径:恒贴 TARGET_DATA ICC(含 sRGB,无分支特判);无效
        // 不贴=灰区(F19 同型;设计 §3.3 通则)。
        if (cs.isValid()) img.setColorSpace(cs);
        return img;
    }

    // 灰度三支契约:决策已在 COLOR_ENCODING 时点完成(支3 早退),此处
    // 只消费结果(设计 §3.3;支2/支3 由决策纯函数矩阵 TDD 锁)。
    if (grayOutcome == JxlGrayColorOutcome::Fail) return {};
    if (plan.route == JxlOutputRoute::DirectQImage) {
        // 纯灰:UseIcc → 贴 Gray 标签(Gray 模型贴灰度格式,合法);
        // ContinueUntagged → 无标签(=sRGB 消费)。
        if (grayOutcome == JxlGrayColorOutcome::UseIcc) img.setColorSpace(cs);
        return img;
    }
    // 灰+α:扩 RGBA 后禁止携带 Gray 标签;非 sRGB 灰先在灰度域转 sRGB。
    const bool needConvert = grayOutcome == JxlGrayColorOutcome::UseIcc &&
                             !isSrgbEquivalentGray(cs);
    return expandGrayAlpha(inter, w, h, interStride, plan,
                           info.alpha_premultiplied != 0, cs, needConvert);
}

// Embedded JXL preview fast path (JXL_DEC_PREVIEW_IMAGE): decodes only the
// codestream preview frame when have_preview is true and preview dimensions
// cover targetSize, preserving exact TARGET_DATA ICC / grayscale color rules.
// Returns null QImage on any mismatch/corruption so readFrameScaled falls back
// cleanly to decodeFirstFrame (FM-07).
QImage tryDecodePreviewFrame(const QByteArray& bytes, const QSize& targetSize) {
    DecPtr dec(JxlDecoderCreate(nullptr));
    if (!dec) return {};
    if (JxlDecoderSubscribeEvents(
            dec.get(),
            JXL_DEC_BASIC_INFO | JXL_DEC_COLOR_ENCODING | JXL_DEC_PREVIEW_IMAGE) !=
        JXL_DEC_SUCCESS) {
        return {};
    }
    if (JxlDecoderSetInput(dec.get(),
                           reinterpret_cast<const uint8_t*>(bytes.constData()),
                           size_t(bytes.size())) != JXL_DEC_SUCCESS) {
        return {};
    }
    JxlDecoderCloseInput(dec.get());

    JxlBasicInfo info{};
    JxlOutputPlan plan{};
    QImage img;
    std::vector<uint8_t> inter;
    size_t interStride = 0;
    QColorSpace cs;
    JxlGrayColorOutcome grayOutcome = JxlGrayColorOutcome::Fail;
    bool bufferSet = false;

    for (;;) {
        const JxlDecoderStatus st = JxlDecoderProcessInput(dec.get());
        if (st == JXL_DEC_BASIC_INFO) {
            if (JxlDecoderGetBasicInfo(dec.get(), &info) != JXL_DEC_SUCCESS) return {};
            if (!info.have_preview ||
                int(info.preview.xsize) < targetSize.width() ||
                int(info.preview.ysize) < targetSize.height() ||
                !jxlWithinPixelLimit(info.preview.xsize, info.preview.ysize, bytes.size())) {
                return {};
            }
            plan = jxlSelectOutputPlan(
                info.bits_per_sample, info.exponent_bits_per_sample,
                info.num_color_channels, info.alpha_bits,
                info.alpha_exponent_bits, info.alpha_premultiplied != 0);
        } else if (st == JXL_DEC_COLOR_ENCODING) {
            const QByteArray icc = readTargetDataIcc(dec.get());
            cs = icc.isEmpty() ? QColorSpace() : QColorSpace::fromIccProfile(icc);
            if (info.num_color_channels == 1) {
                const JxlGrayEncoded encodedGray =
                    cs.isValid() ? JxlGrayEncoded::Unavailable
                                 : classifyEncodedGray(dec.get());
                grayOutcome = jxlGrayColorDecision(cs.isValid(), encodedGray);
                if (grayOutcome == JxlGrayColorOutcome::Fail) return {};
            }
        } else if (st == JXL_DEC_NEED_PREVIEW_OUT_BUFFER) {
            if (bufferSet || !info.have_preview) return {};
            bufferSet = true;
            const JxlPixelFormat fmt{plan.numChannels,
                                     plan.sixteenBit ? JXL_TYPE_UINT16 : JXL_TYPE_UINT8,
                                     JXL_NATIVE_ENDIAN, /*align=*/4};
            size_t need = 0;
            if (JxlDecoderPreviewOutBufferSize(dec.get(), &fmt, &need) != JXL_DEC_SUCCESS)
                return {};
            const size_t rowBytes = size_t(info.preview.xsize) * plan.numChannels *
                                    (plan.sixteenBit ? 2 : 1);
            const size_t stride = (rowBytes + 3) & ~size_t(3);
            const size_t full = stride * info.preview.ysize;
            if (need > full || need < full - stride + rowBytes) return {};
            if (plan.route == JxlOutputRoute::DirectQImage) {
                img = QImage(int(info.preview.xsize), int(info.preview.ysize), plan.format);
                if (img.isNull() || size_t(img.bytesPerLine()) != stride ||
                    size_t(img.sizeInBytes()) < need) {
                    return {};
                }
                if (JxlDecoderSetPreviewOutBuffer(
                        dec.get(), &fmt, img.bits(), size_t(img.sizeInBytes())) !=
                    JXL_DEC_SUCCESS) {
                    return {};
                }
            } else {
                inter.resize(full);
                interStride = stride;
                if (JxlDecoderSetPreviewOutBuffer(dec.get(), &fmt, inter.data(), full) !=
                    JXL_DEC_SUCCESS) {
                    return {};
                }
            }
        } else if (st == JXL_DEC_PREVIEW_IMAGE) {
            if (!bufferSet) return {};
            break;
        } else {
            return {};
        }
    }

    const int pw = int(info.preview.xsize);
    const int ph = int(info.preview.ysize);
    if (info.num_color_channels != 1) {
        if (cs.isValid()) img.setColorSpace(cs);
        return img;
    }
    if (grayOutcome == JxlGrayColorOutcome::Fail) return {};
    if (plan.route == JxlOutputRoute::DirectQImage) {
        if (grayOutcome == JxlGrayColorOutcome::UseIcc) img.setColorSpace(cs);
        return img;
    }
    const bool needConvert =
        grayOutcome == JxlGrayColorOutcome::UseIcc && !isSrgbEquivalentGray(cs);
    return expandGrayAlpha(inter, pw, ph, interStride, plan,
                           info.alpha_premultiplied != 0, cs, needConvert);
}

// 流:open 时仅探针 BASIC_INFO(轻),readFrame 才全解;字节由本流持有。
class JxlStream final : public IImageStream {
public:
    JxlStream(QByteArray bytes, QSize size, bool hasPreview)
        : m_bytes(std::move(bytes)), m_size(size), m_hasPreview(hasPreview) {}

    QSize  size() const noexcept override { return m_size; }
    int    frameCount() const noexcept override { return 1; }  // 动画仅首帧
    QImage readFrame(int index) override {
        if (index != 0) return {};
        janus::base::HeavyWorkPermit permit;
        // 实现审(高1):门禁内的大图(近 128MP 灰+α 深位)中转缓冲/
        // alpha 数组等标准容器分配可抛 bad_alloc——护栏承诺「失败可控」,
        // 在解码入口统一吸收为错误态,不让解码线程带异常出逃。
        try {
            return decodeFirstFrame(m_bytes);
        } catch (const std::bad_alloc&) {
            return {};
        }
    }

    QImage readFrameScaled(int index, const QSize& targetSize) override {
        if (index != 0) return {};
        if (targetSize.isEmpty() ||
            (m_size.width() <= targetSize.width() && m_size.height() <= targetSize.height())) {
            return readFrame(0);
        }
        janus::base::HeavyWorkPermit permit;
        try {
            if (m_hasPreview) {
                QImage preview = tryDecodePreviewFrame(m_bytes, targetSize);
                if (!preview.isNull()) {
                    if (preview.size() == targetSize) return preview;
                    return preview.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                }
            }
            QImage full = decodeFirstFrame(m_bytes);
            if (full.isNull() ||
                (full.width() <= targetSize.width() && full.height() <= targetSize.height())) {
                return full;
            }
            return full.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        } catch (const std::bad_alloc&) {
            return {};
        }
    }

private:
    QByteArray m_bytes;
    QSize      m_size;
    bool       m_hasPreview = false;
};

}  // namespace

bool JxlImageSource::canHandle(const QByteArray& magic,
                               const QString& filePath) const {
    if (jxlAcceptsExtension(QFileInfo(filePath).suffix().toLower())) return true;
    return jxlAcceptsMagic(magic);
}

std::unique_ptr<IImageStream> JxlImageSource::open(const QString& filePath) {
    janus::base::HeavyWorkPermit permit;
    // 经 QFile 整读内存(Windows 中文路径安全;先例 HeifImageSource);
    // readAll 前文件级上限 512MB,像素门禁在 BASIC_INFO 后(设计 §3.2)。
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) return nullptr;
    constexpr qint64 kMaxJxlFileBytes = 256LL * 1024 * 1024;
    if (f.size() < 0 || f.size() > kMaxJxlFileBytes) return nullptr;
    // 实现审(低4):size() 检查与读取之间文件可被外部增长(TOCTOU)
    // ——限量读取封顶,超限即拒,不依赖两次观测一致。
    QByteArray bytes = f.read(kMaxJxlFileBytes + 1);
    f.close();
    if (bytes.size() < 2 || qint64(bytes.size()) > kMaxJxlFileBytes)
        return nullptr;

    JxlBasicInfo info{};
    if (!probeBasicInfo(bytes, &info)) return nullptr;   // 坏档/截断让位回退
    if (!jxlWithinPixelLimit(info.xsize, info.ysize, bytes.size())) return nullptr;
    // 门禁通过 ⇒ 两维 ≤1e6,可无损转 int(设计 §3.1)。
    const QSize size(int(info.xsize), int(info.ysize));
    return std::make_unique<JxlStream>(std::move(bytes), size, info.have_preview != 0);
}

QStringList JxlImageSource::supportedExtensions() const {
    return jxlSupportedExtensions();
}

}  // namespace janus::core
