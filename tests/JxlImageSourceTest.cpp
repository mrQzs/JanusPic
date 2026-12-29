// F20(规划P36):JPEG XL 解码源(libjxl v0.12.0 五库静态编入)。
// 设计 docs/design/F20-jxl-decode.md(六轮 Codex 审)§5 测试计划全量:
// 纯函数矩阵(认领/门禁/输出计划/状态机/灰度决策)+ 样张真值 E2E +
// 色彩契约矩阵 + registry 端到端。样张 tests/fixtures/jxl/(全自造,
// 来源与生成命令见同目录 README.md;cjxl 七张 + JxlEncoder 生成器
// 六张)。私有源直接实例化(先例 tHeifImageSource)。
// 能力是编译期的(本测试 target 仅在 JANUS_HAS_LIBJXL 下构建),无
// 运行时 QSKIP 门;配置期静默禁用由 tWicRegistryE2E::jxlCapabilityHardGate
// (无条件构建)+ 验收命令 --no-tests=error 兜(设计 §5.1)。

#include "JxlImageSource.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"

#include <jxl/decode.h>

#include <QtTest>
#include <QColorSpace>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#include <cstring>

using namespace janus;

namespace {

QString fixturePath(const char* name) {
    return QStringLiteral(JANUS_TEST_FIXTURES) + QLatin1Char('/') +
           QLatin1String(name);
}

QByteArray containerMagic() {
    static constexpr unsigned char kBox[12] = {0x00, 0x00, 0x00, 0x0C, 'J',
                                               'X',  'L',  ' ',  0x0D, 0x0A,
                                               0x87, 0x0A};
    return QByteArray(reinterpret_cast<const char*>(kBox), 12);
}

// linear→sRGB 传递函数真值(IEC 61966-2-1),灰度域转换断言用。
int linearToSrgb8(int v) {
    const double x = v / 255.0;
    const double s = x <= 0.0031308 ? 12.92 * x
                                    : 1.055 * std::pow(x, 1.0 / 2.4) - 0.055;
    return int(std::lround(s * 255.0));
}

}  // namespace

class JxlImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        // 样张存在性与解码能力无关,全部无条件断言(F19 §5.5 先例)。
        for (const char* f :
             {"rgb8_blocks_lossless.jxl", "alpha_tri_lossless.jxl",
              "rgb16_grad_lossless.jxl", "gray16_grad_lossless.jxl",
              "gray8_lossless.jxl", "graya8_lossless.jxl",
              "lineargray8_lossless.jxl", "rgb8_a16_tri_lossless.jxl",
              "lineargray_alpha_straight.jxl", "lineargray_alpha_premul.jxl",
              "anim2_rgb8_lossless.jxl", "icc_passthrough_lossless.jxl",
              "p3_enum_lossy.jxl"})
            QVERIFY2(QFile::exists(fixturePath(f)),
                     qPrintable(QStringLiteral("样张缺失:%1")
                                    .arg(QLatin1String(f))));
    }

    // ---- 纯函数:认领(设计 §3.1/§5.2-1) ------------------------------
    void acceptsMagicForms() {
        // 裸码流 FF 0A。
        QVERIFY(core::jxlAcceptsMagic(QByteArrayLiteral("\xFF\x0A")));
        QVERIFY(core::jxlAcceptsMagic(QByteArrayLiteral("\xFF\x0A") +
                                      QByteArray(62, 'x')));
        // 容器 12 字节签名盒。
        QVERIFY(core::jxlAcceptsMagic(containerMagic()));
        QVERIFY(core::jxlAcceptsMagic(containerMagic() + QByteArray(52, 'y')));
        // 负例:JPEG/PNG/HEIF ftyp/截断容器头/空。
        QVERIFY(!core::jxlAcceptsMagic(QByteArrayLiteral("\xFF\xD8\xFF\xE0")));
        QVERIFY(!core::jxlAcceptsMagic(
            QByteArrayLiteral("\x89PNG\r\n\x1a\n")));
        QByteArray ftyp(12, '\0');
        ftyp[3] = 12;
        std::memcpy(ftyp.data() + 4, "ftypavif", 8);
        QVERIFY(!core::jxlAcceptsMagic(ftyp));
        QVERIFY(!core::jxlAcceptsMagic(containerMagic().left(11)));
        QVERIFY(!core::jxlAcceptsMagic(QByteArray()));
    }

    void acceptsExtensionAndReports() {
        QVERIFY(core::jxlAcceptsExtension(QStringLiteral("jxl")));
        QVERIFY(!core::jxlAcceptsExtension(QStringLiteral("jpg")));
        QVERIFY(!core::jxlAcceptsExtension(QStringLiteral("heic")));
        QVERIFY(!core::jxlAcceptsExtension(QString()));
        QCOMPARE(core::jxlSupportedExtensions(),
                 QStringList{QStringLiteral("jxl")});
        core::JxlImageSource src;
        QVERIFY(src.canHandle(QByteArray(), QStringLiteral("a/b.JXL")));
        QVERIFY(src.canHandle(containerMagic(), QStringLiteral("noext")));
        QVERIFY(!src.canHandle(QByteArray(), QStringLiteral("a/b.png")));
    }

    // ---- 纯函数:像素门禁(设计 §3.1/§5.2-2;uint32 域显式) -----------
    void pixelLimitBoundary() {
        QVERIFY(core::jxlWithinPixelLimit(1, 1));
        QVERIFY(core::jxlWithinPixelLimit(8192, 6553));     // 53,682,176 ≤ 上限
        QVERIFY(!core::jxlWithinPixelLimit(8192, 6554));    // 超一行
        QVERIFY(core::jxlWithinPixelLimit(8000, 6000, 100LL << 20));
        QVERIFY(!core::jxlWithinPixelLimit(8000, 6000, 120LL << 20));
        QVERIFY(core::jxlWithinPixelLimit(1'000'000, 1));   // 单维上限
        QVERIFY(!core::jxlWithinPixelLimit(1'000'001, 1));  // 单维超限
        QVERIFY(!core::jxlWithinPixelLimit(0, 100));
        QVERIFY(!core::jxlWithinPixelLimit(100, 0));
        // uint32 域边界:溢出/int 截断在构造上不可达(二/首轮审中级项)。
        QVERIFY(!core::jxlWithinPixelLimit(0xFFFFFFFFu, 0xFFFFFFFFu));
        QVERIFY(!core::jxlWithinPixelLimit(0xFFFFFFFFu, 1));
        QVERIFY(!core::jxlWithinPixelLimit(quint32(INT_MAX) + 1u, 1));
        QVERIFY(!core::jxlWithinPixelLimit(1'000'000, 1'000'000));  // 1e12 px
    }

    // ---- 纯函数:输出计划矩阵(设计 §3.3/§5.2-3;alpha 独立位深) ------
    void outputPlanMatrix() {
        using core::JxlOutputRoute;
        const auto plan = core::jxlSelectOutputPlan;
        // RGB8:直写 RGBA8888,4 通道。
        auto p = plan(8, 0, 3, 0, 0, false);
        QVERIFY(p.route == JxlOutputRoute::DirectQImage);
        QVERIFY(!p.sixteenBit);
        QCOMPARE(p.numChannels, 4u);
        QCOMPARE(p.format, QImage::Format_RGBA8888);
        // RGB16 / RGB-f16:deep → RGBA64。
        QCOMPARE(plan(16, 0, 3, 0, 0, false).format, QImage::Format_RGBA64);
        QVERIFY(plan(16, 5, 3, 0, 0, false).sixteenBit);   // 浮点样本
        // RGB8+A8 直α/预乘。
        QCOMPARE(plan(8, 0, 3, 8, 0, false).format, QImage::Format_RGBA8888);
        QCOMPARE(plan(8, 0, 3, 8, 0, true).format,
                 QImage::Format_RGBA8888_Premultiplied);
        // RGB8+A16 / RGB8+A-f16:alpha 独立维度拉 deep(三轮审⑯根因)。
        p = plan(8, 0, 3, 16, 0, false);
        QVERIFY(p.sixteenBit);
        QCOMPARE(p.format, QImage::Format_RGBA64);
        QVERIFY(plan(8, 0, 3, 16, 5, false).sixteenBit);
        // Gray8/Gray16:直写灰度格式,1 通道。
        p = plan(8, 0, 1, 0, 0, false);
        QVERIFY(p.route == JxlOutputRoute::DirectQImage);
        QCOMPARE(p.numChannels, 1u);
        QCOMPARE(p.format, QImage::Format_Grayscale8);
        QCOMPARE(plan(16, 0, 1, 0, 0, false).format,
                 QImage::Format_Grayscale16);
        // 灰+α:2 通道中转,最终 RGBA;Gray8+A16 deep;预乘映射。
        p = plan(8, 0, 1, 8, 0, false);
        QVERIFY(p.route == JxlOutputRoute::GrayAlphaIntermediate);
        QCOMPARE(p.numChannels, 2u);
        QCOMPARE(p.format, QImage::Format_RGBA8888);
        QCOMPARE(plan(8, 0, 1, 16, 0, false).format, QImage::Format_RGBA64);
        QCOMPARE(plan(8, 0, 1, 8, 0, true).format,
                 QImage::Format_RGBA8888_Premultiplied);
        QCOMPARE(plan(16, 0, 1, 16, 0, true).format,
                 QImage::Format_RGBA64_Premultiplied);
    }

    // ---- 纯函数:事件循环状态机全转移(设计 §3.2/§5.2-3a) -------------
    void loopStepMatrix() {
        using core::JxlLoopAction;
        core::JxlLoopState s0;   // 初始:全 false
        // 正常序:BASIC_INFO → COLOR_ENCODING → NEED_BUFFER → FULL_IMAGE。
        auto st = core::jxlLoopStep(JXL_DEC_BASIC_INFO, true, s0);
        QVERIFY(st.action == JxlLoopAction::Continue);
        QVERIFY(st.next.basicInfoSeen);
        st = core::jxlLoopStep(JXL_DEC_COLOR_ENCODING, true, st.next);
        QVERIFY(st.action == JxlLoopAction::Continue);
        st = core::jxlLoopStep(JXL_DEC_NEED_IMAGE_OUT_BUFFER, true, st.next);
        QVERIFY(st.action == JxlLoopAction::SetBuffer);
        QVERIFY(st.next.outputBufferSet);
        st = core::jxlLoopStep(JXL_DEC_FULL_IMAGE, true, st.next);
        QVERIFY(st.action == JxlLoopAction::Done);
        QVERIFY(st.next.fullImageSeen);
        // 非法序列一律 Fail(五类,设计 §3.2)。
        QVERIFY(core::jxlLoopStep(JXL_DEC_SUCCESS, true, s0).action ==
                JxlLoopAction::Fail);   // SUCCESS-before-FULL_IMAGE
        QVERIFY(core::jxlLoopStep(JXL_DEC_NEED_MORE_INPUT, true, s0).action ==
                JxlLoopAction::Fail);   // CloseInput 后截断
        core::JxlLoopState sInfo;
        sInfo.basicInfoSeen = true;
        QVERIFY(core::jxlLoopStep(JXL_DEC_FULL_IMAGE, true, sInfo).action ==
                JxlLoopAction::Fail);   // FULL_IMAGE-before-buffer
        core::JxlLoopState sBuf;
        sBuf.basicInfoSeen = sBuf.outputBufferSet = true;
        QVERIFY(core::jxlLoopStep(JXL_DEC_NEED_IMAGE_OUT_BUFFER, true, sBuf)
                    .action == JxlLoopAction::Fail);   // 重复索要缓冲
        QVERIFY(core::jxlLoopStep(JXL_DEC_NEED_IMAGE_OUT_BUFFER, true, s0)
                    .action == JxlLoopAction::Fail);   // 未见 BASIC_INFO
        QVERIFY(core::jxlLoopStep(JXL_DEC_ERROR, true, s0).action ==
                JxlLoopAction::Fail);
        QVERIFY(core::jxlLoopStep(0x7FFF, true, s0).action ==
                JxlLoopAction::Fail);   // 未知枚举不放行
        // 输入未闭时 NEED_MORE_INPUT 属正常续喂(契约完整性)。
        QVERIFY(core::jxlLoopStep(JXL_DEC_NEED_MORE_INPUT, false, s0).action ==
                JxlLoopAction::Continue);
        // fullImageSeen 后 SUCCESS → Done(理论不可达仍锁定)。
        core::JxlLoopState sFull;
        sFull.basicInfoSeen = sFull.outputBufferSet = sFull.fullImageSeen = true;
        QVERIFY(core::jxlLoopStep(JXL_DEC_SUCCESS, true, sFull).action ==
                JxlLoopAction::Done);
    }

    // ---- 纯函数:灰度三支契约四格矩阵(设计 §3.3/§5.2-3b) -------------
    void grayColorDecisionMatrix() {
        using core::JxlGrayColorOutcome;
        using core::JxlGrayEncoded;
        QVERIFY(core::jxlGrayColorDecision(true, JxlGrayEncoded::NonSrgb) ==
                JxlGrayColorOutcome::UseIcc);
        QVERIFY(core::jxlGrayColorDecision(false, JxlGrayEncoded::SrgbGray) ==
                JxlGrayColorOutcome::ContinueUntagged);
        QVERIFY(core::jxlGrayColorDecision(false, JxlGrayEncoded::NonSrgb) ==
                JxlGrayColorOutcome::Fail);
        QVERIFY(core::jxlGrayColorDecision(false,
                                           JxlGrayEncoded::Unavailable) ==
                JxlGrayColorOutcome::Fail);
    }

    // ---- E2E:真值样张 -------------------------------------------------
    void decodesRgb8Blocks() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("rgb8_blocks_lossless.jxl"));
        QVERIFY(stream != nullptr);
        QCOMPARE(stream->size(), QSize(2, 2));
        QCOMPARE(stream->frameCount(), 1);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_RGBA8888);
        QCOMPARE(img.pixelColor(0, 0), QColor(255, 0, 0));
        QCOMPARE(img.pixelColor(1, 0), QColor(0, 255, 0));
        QCOMPARE(img.pixelColor(0, 1), QColor(0, 0, 255));
        QCOMPARE(img.pixelColor(1, 1), QColor(255, 255, 255));
        // sRGB 张不得误标 P3(彩色贴标通则;等价 sRGB 标签可接受)。
        QVERIFY(img.colorSpace() != QColorSpace(QColorSpace::DisplayP3));
    }

    void decodesAlphaTri() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("alpha_tri_lossless.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_RGBA8888);
        QCOMPARE(img.size(), QSize(3, 1));
        // 三档 alpha 数值断言(0/128/255;仅 hasAlpha 会假绿,F19 先例)。
        QCOMPARE(img.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(img.pixelColor(1, 0).alpha(), 128);
        QCOMPARE(img.pixelColor(2, 0).alpha(), 255);
        QCOMPARE(img.pixelColor(1, 0).green(), 255);   // 直α色值无损保留
        QCOMPARE(img.pixelColor(2, 0).blue(), 255);
    }

    void deepRgb16ToRgba64() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("rgb16_grad_lossless.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_RGBA64);
        QCOMPARE(img.size(), QSize(4, 1));
        const auto* px = reinterpret_cast<const quint16*>(img.constScanLine(0));
        const quint16 expR[4] = {0, 21845, 43690, 65535};
        for (int x = 0; x < 4; ++x) {
            QCOMPARE(px[x * 4 + 0], expR[x]);
            QCOMPARE(px[x * 4 + 1], quint16(65535 - expR[x]));
            QCOMPARE(px[x * 4 + 2], quint16(expR[x] / 2));
            QCOMPARE(px[x * 4 + 3], quint16(65535));   // 无α补满量程
        }
    }

    void deep16GrayToGrayscale16() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("gray16_grad_lossless.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_Grayscale16);   // 三轮审⑮口径
        QCOMPARE(img.size(), QSize(5, 1));
        const auto* px = reinterpret_cast<const quint16*>(img.constScanLine(0));
        const quint16 exp[5] = {0, 16384, 32768, 49152, 65535};
        for (int x = 0; x < 5; ++x) QCOMPARE(px[x], exp[x]);
    }

    void decodesGray8() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("gray8_lossless.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_Grayscale8);
        const uchar* px = img.constScanLine(0);
        QCOMPARE(int(px[0]), 0);
        QCOMPARE(int(px[1]), 128);
        QCOMPARE(int(px[2]), 255);
    }

    void decodesGrayAlphaSrgb() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("graya8_lossless.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        // sRGB 灰+α:扩 RGBA 无转换,(G,G,G,A) 精确;无 Gray 标签外带
        // (Qt 契约,三轮审⑬)。
        QCOMPARE(img.format(), QImage::Format_RGBA8888);
        QCOMPARE(img.pixelColor(0, 0), QColor(64, 64, 64, 0));
        QCOMPARE(img.pixelColor(1, 0), QColor(128, 128, 128, 128));
        QCOMPARE(img.pixelColor(2, 0), QColor(192, 192, 192, 255));
        QVERIFY(img.colorSpace().colorModel() != QColorSpace::ColorModel::Gray);
    }

    void decodesDeepAlpha() {
        // RGB8+A16 混合位深(三轮审⑯:纯函数矩阵之外必须 E2E 锁)。
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("rgb8_a16_tri_lossless.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_RGBA64);
        QCOMPARE(img.size(), QSize(3, 1));
        const auto* px = reinterpret_cast<const quint16*>(img.constScanLine(0));
        const quint16 expA[3] = {0, 32768, 65535};
        const quint16 expRgb[3][3] = {
            {65535, 0, 0}, {0, 65535, 0}, {0, 0, 65535}};   // 8bit→16 全量程
        for (int x = 0; x < 3; ++x) {
            QCOMPARE(px[x * 4 + 3], expA[x]);   // A16 不被截 8bit
            for (int c = 0; c < 3; ++c) QCOMPARE(px[x * 4 + c], expRgb[x][c]);
        }
    }

    // ---- 色彩契约矩阵(设计 §5.2-8) ------------------------------------
    void linearGrayHardGate() {
        // 灰度契约硬门(二轮审⑫):Qt 6.10 Gray 模型,无「记灰区」降级。
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("lineargray8_lossless.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_Grayscale8);
        const QColorSpace cs = img.colorSpace();
        QVERIFY2(cs.isValid(), "linear-gray 必须携带有效标签(设计 §3.3)");
        QCOMPARE(cs.colorModel(), QColorSpace::ColorModel::Gray);
        QCOMPARE(cs.transferFunction(), QColorSpace::TransferFunction::Linear);
        // 数据无损直出(不转换):0/128/255 原值。
        const uchar* px = img.constScanLine(0);
        QCOMPARE(int(px[1]), 128);
        // 消费面联测(§5.2-7):带 Gray 标签的灰度图经 Qt CMS 转 sRGB
        // 可用且数值正确(中灰 128 线性 → ~188 sRGB)。
        const QImage srgb =
            img.convertedToColorSpace(QColorSpace(QColorSpace::SRgb));
        QVERIFY(!srgb.isNull());
        const QColor mid = srgb.pixelColor(1, 0);
        QVERIFY2(qAbs(mid.red() - linearToSrgb8(128)) <= 3,
                 qPrintable(QStringLiteral("mid=%1 exp≈%2")
                                .arg(mid.red())
                                .arg(linearToSrgb8(128))));
    }

    void linearGrayAlphaStraightConverts() {
        // ⑬:非 sRGB 灰+α → 灰度域先转 sRGB 再扩 RGBA,无 Gray 标签。
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("lineargray_alpha_straight.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_RGBA8888);
        QVERIFY(img.colorSpace().colorModel() != QColorSpace::ColorModel::Gray);
        const int exp[3] = {linearToSrgb8(64), linearToSrgb8(128),
                            linearToSrgb8(192)};
        const int expA[3] = {0, 128, 255};
        for (int x = 0; x < 3; ++x) {
            const QColor c = img.pixelColor(x, 0);
            QVERIFY2(qAbs(c.red() - exp[x]) <= 3 && c.red() == c.green() &&
                         c.green() == c.blue(),
                     qPrintable(QStringLiteral("x=%1 got=%2 exp≈%3")
                                    .arg(x)
                                    .arg(c.red())
                                    .arg(exp[x])));
            QCOMPARE(c.alpha(), expA[x]);
        }
    }

    void linearGrayAlphaPremulOrder() {
        // ⑲:预乘灰+α 的「去预乘 → 转换 → 重预乘」顺序真值(α=0 → 0;
        // 预乘值直接过非线性变换是确定性亮度错,此用例即其证伪器)。
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("lineargray_alpha_premul.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.format(), QImage::Format_RGBA8888_Premultiplied);
        // px0:premul(0,α0) → 全 0。
        const auto* px = reinterpret_cast<const quint32*>(img.constScanLine(0));
        QCOMPARE(px[0], 0u);
        // px1:premul 灰 64@α128 → 去预乘 128 → sRGB ≈188 → 重预乘 ≈94。
        const QColor c1 = img.pixelColor(1, 0);   // pixelColor 返回直α语义
        QCOMPARE(c1.alpha(), 128);
        QVERIFY2(qAbs(c1.red() - linearToSrgb8(128)) <= 4,
                 qPrintable(QStringLiteral("got=%1 exp≈%2(若≈%3 即漏去预乘)")
                                .arg(c1.red())
                                .arg(linearToSrgb8(128))
                                .arg(linearToSrgb8(64))));
        // px2:α255 无预乘差 → ≈225。
        QVERIFY(qAbs(img.pixelColor(2, 0).red() - linearToSrgb8(192)) <= 4);
    }

    void iccPassthroughTagged() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("icc_passthrough_lossless.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.size(), QSize(2, 2));
        // ICC 透传:数据不转换(无损原值),标签为该 ICC 解析结果
        // (与 gen/p3_paris.icc 同源,测试独立解析对账,F19 复核中4 先例)。
        QCOMPARE(img.pixelColor(0, 0), QColor(255, 0, 0));
        QCOMPARE(img.pixelColor(1, 1), QColor(128, 128, 128));
        QFile icc(fixturePath("gen/p3_paris.icc"));
        QVERIFY(icc.open(QIODevice::ReadOnly));
        const QColorSpace expected = QColorSpace::fromIccProfile(icc.readAll());
        QVERIFY(expected.isValid());
        QVERIFY2(img.colorSpace().isValid(), "ICC 透传张必须携带标签");
        QCOMPARE(img.colorSpace(), expected);
    }

    void p3EnumLossyTagged() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("p3_enum_lossy.jxl"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QCOMPARE(img.size(), QSize(8, 8));
        // XYB 有损:TARGET_DATA 合成 P3 ICC 有效;像素容差断言。
        QVERIFY2(img.colorSpace().isValid(), "P3 enum 张应携带合成 ICC 标签");
        QVERIFY(img.colorSpace() != QColorSpace(QColorSpace::SRgb));
        const QColor c = img.pixelColor(4, 4);
        // 实现审(低5):三通道齐断,防蓝通道回归假绿(真值 144,144,111)。
        QVERIFY(qAbs(c.red() - 4 * 36) <= 32 && qAbs(c.green() - 4 * 36) <= 32 &&
                qAbs(c.blue() - (255 - 4 * 36)) <= 32);
    }

    // ---- 动画静态语义 / 截断 / registry ---------------------------------
    void animatedFirstFrameOnly() {
        core::JxlImageSource src;
        auto stream = src.open(fixturePath("anim2_rgb8_lossless.jxl"));
        QVERIFY(stream != nullptr);
        QCOMPARE(stream->size(), QSize(2, 2));
        QCOMPARE(stream->frameCount(), 1);   // 设计非目标边界:仅首帧
        const QImage first = stream->readFrame(0);
        QVERIFY(!first.isNull());
        QCOMPARE(first.pixelColor(0, 0), QColor(255, 0, 0));   // 帧1 全红
        QVERIFY(stream->readFrame(1).isNull());
    }

    void truncatedFileFailsCleanly() {
        // 设计 §5.2-10:CloseInput 后 NEED_MORE_INPUT=截断 → 错误态,
        // 不吃死不死循环(open null 或 readFrame 空,两口径均合法)。
        QFile whole(fixturePath("rgb16_grad_lossless.jxl"));
        QVERIFY(whole.open(QIODevice::ReadOnly));
        const QByteArray full = whole.readAll();
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString cut = tmp.filePath(QStringLiteral("cut.jxl"));
        QFile out(cut);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(full.left(full.size() * 6 / 10));
        out.close();
        core::JxlImageSource src;
        auto stream = src.open(cut);
        if (stream) QVERIFY(stream->readFrame(0).isNull());
    }

    void registryOpensJxlEndToEnd() {
        // 设计 §5.3:经 CoreContext 内建 registry 整链可用(注册/分流/
        // 解码);扩展名聚合含 jxl(打开对话框/目录扫描的来源)。
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("JxlRegistryE2E"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        QVERIFY(ctx.imageSources()->supportedExtensions().contains(
            QStringLiteral("jxl")));
        auto stream =
            ctx.imageSources()->open(fixturePath("rgb8_blocks_lossless.jxl"));
        QVERIFY2(stream != nullptr, "registry 应经 JxlImageSource 打开 .jxl");
        QCOMPARE(stream->size(), QSize(2, 2));
        QCOMPARE(stream->readFrame(0).pixelColor(1, 1),
                 QColor(255, 255, 255));
    }

    void readFrameScaledPreservesIccAndDeepColor() {
        core::JxlImageSource src;
        auto iccStream = src.open(fixturePath("icc_passthrough_lossless.jxl"));
        QVERIFY(iccStream != nullptr);
        const QSize iccFull = iccStream->size();
        const QImage iccScaled = iccStream->readFrameScaled(
            0, QSize(std::max(1, iccFull.width() / 2), std::max(1, iccFull.height() / 2)));
        QVERIFY(!iccScaled.isNull());
        QVERIFY(iccScaled.colorSpace().isValid());
        QVERIFY(iccStream->readFrameScaled(1, QSize(1, 1)).isNull());

        auto deepStream = src.open(fixturePath("rgb16_grad_lossless.jxl"));
        QVERIFY(deepStream != nullptr);
        const QSize deepFull = deepStream->size();
        const QImage deepScaled = deepStream->readFrameScaled(
            0, QSize(std::max(1, deepFull.width() / 2), std::max(1, deepFull.height() / 2)));
        QVERIFY(!deepScaled.isNull());
        QCOMPARE(deepScaled.format(), QImage::Format_RGBA64);
    }
};

QTEST_GUILESS_MAIN(JxlImageSourceTest)
#include "JxlImageSourceTest.moc"
