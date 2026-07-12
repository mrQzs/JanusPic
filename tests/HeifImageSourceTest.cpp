// 片H1:HEIC/HEIF 解码源(libheif + libde265)。
// F19:AVIF(dav1d 静态编入)+ nclx 解码契约矩阵(设计
// docs/design/F19-avif-decode.md §5,四轮 Codex 审)。
// 样张:tests/fixtures/heif/(来源声明见同目录 README.md)——
//   rainbow-451x461.heic:HEVC 8-bit + ICC(prof)——兼作 HEIC ICC
//   passthrough 路径锁;
//   uncompressed_comp_B16R16G16.heif:ISO 23001-17 无压缩 16-bit,
//   锁「高位深 → RGBA64 直通」不被降 8;
//   sdr_p3_lossless/sdr_p3_m6/alpha_tri_lossless:自造真值张(F19);
//   colors_sdr_srgb/cosmos1650/paris_icc/colors-animated:libavif 官方。
// 私有源直接实例化(先例 tOpenCvImageSource);registry 级用例锁端到端
// 注册与分流。10/12-bit HEVC 扩位映射无样张,留人工(先例 RAW A6)。
// AVIF 解码用例按运行时能力门控(旧 3rdparty 无 AV1 → QSKIP 优雅降级);
// 认领口径由纯函数双分支恒测,不依赖真实能力(设计 §5.2)。

#include "HeifImageSource.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/Precision.h"

#include <QtTest>
#include <QColorSpace>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>

#include <cstring>

using namespace janus;

namespace {

QString fixturePath(const char* name) {
    // 构建树运行:固件按源码树绝对路径定位(CMake 注入 JANUS_TEST_FIXTURES)。
    return QStringLiteral(JANUS_TEST_FIXTURES) + QLatin1Char('/') +
           QLatin1String(name);
}

// 12 字节最小 ftyp 头:[size=12]['ftyp'][brand],喂 canHandle/heifAcceptsMagic。
QByteArray ftypMagic(const char* brand) {
    QByteArray m(12, '\0');
    m[3] = 12;
    std::memcpy(m.data() + 4, "ftyp", 4);
    std::memcpy(m.data() + 8, brand, 4);
    return m;
}

}  // namespace

class HeifImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        // 样张存在性与解码能力无关,全部无条件断言(设计 §5.5)。
        for (const char* f : {"rainbow-451x461.heic",
                              "uncompressed_comp_B16R16G16.heif",
                              "simple_osm_tile_meta.avif",
                              "simple_osm_tile_alpha.avif",
                              "sdr_p3_lossless.avif", "sdr_p3_m6.avif",
                              "alpha_tri_lossless.avif",
                              "colors_sdr_srgb.avif",
                              "cosmos1650_yuv444_10bpc_p3pq.avif",
                              "paris_icc_exif_xmp.avif",
                              "colors-animated-8bpc.avif"})
            QVERIFY2(QFile::exists(fixturePath(f)),
                     qPrintable(QStringLiteral("样张缺失:%1")
                                    .arg(QLatin1String(f))));
    }

    // F19 §5.1:AV1 能力硬门——默认 QSKIP;交付验收/换机重建后以
    // cmake -E env JANUS_REQUIRE_AV1=1 ctest -C Release -R HeifImageSource
    // 强制。libheif 的 find_package(DAV1D) 非 REQUIRED,静默降级出的
    // heif.dll 在其他用例里全绿(全 QSKIP),唯此处必红。
    void av1CapabilityHardGate() {
        if (!qEnvironmentVariableIsSet("JANUS_REQUIRE_AV1"))
            QSKIP("未设 JANUS_REQUIRE_AV1(日常运行对旧 3rdparty 优雅降级)");
        QVERIFY2(core::heifHasAv1Decoder(),
                 "JANUS_REQUIRE_AV1=1 但无 AV1 解码器:heif.dll 疑似"
                 "构建静默降级产物(配置摘要缺 Dav1d built-in 行)");
    }

    // F19 §5.2/§3.1:认领口径纯函数——hasAv1 两分支恒测,不依赖真实
    // 运行时能力(单个测试二进制只能跑到真实能力的一个分支,语义反转
    // 后 false 分支若无此面会长期失覆盖,二轮审中级项)。
    void claimFunctionsCoverBothCapabilityBranches() {
        // 扩展名:avif 随能力;HEVC 系恒认;无关扩展恒拒。
        QVERIFY(core::heifAcceptsExtension(QStringLiteral("avif"), true));
        QVERIFY(!core::heifAcceptsExtension(QStringLiteral("avif"), false));
        for (bool hasAv1 : {true, false}) {
            QVERIFY(core::heifAcceptsExtension(QStringLiteral("heic"), hasAv1));
            QVERIFY(core::heifAcceptsExtension(QStringLiteral("heif"), hasAv1));
            QVERIFY(core::heifAcceptsExtension(QStringLiteral("hif"), hasAv1));
            QVERIFY(!core::heifAcceptsExtension(QStringLiteral("jpg"), hasAv1));
        }
        // ftyp brand:avif/avis 随能力;HEVC 系与 MIAF 通用 brand 恒认;
        // 视频 brand 恒拒。
        QVERIFY(core::heifAcceptsMagic(ftypMagic("avif"), true));
        QVERIFY(!core::heifAcceptsMagic(ftypMagic("avif"), false));
        QVERIFY(core::heifAcceptsMagic(ftypMagic("avis"), true));
        QVERIFY(!core::heifAcceptsMagic(ftypMagic("avis"), false));
        for (bool hasAv1 : {true, false}) {
            QVERIFY(core::heifAcceptsMagic(ftypMagic("heic"), hasAv1));
            QVERIFY(core::heifAcceptsMagic(ftypMagic("mif1"), hasAv1));
            QVERIFY(!core::heifAcceptsMagic(ftypMagic("mp42"), hasAv1));
            QVERIFY(!core::heifAcceptsMagic(QByteArray(8, 'x'), hasAv1));
        }
        // supportedExtensions 上报口径(文件对话框/目录扫描面,防假可用)。
        QVERIFY(core::heifSupportedExtensions(true)
                    .contains(QStringLiteral("avif")));
        QVERIFY(!core::heifSupportedExtensions(false)
                     .contains(QStringLiteral("avif")));
        for (bool hasAv1 : {true, false})
            QVERIFY(core::heifSupportedExtensions(hasAv1)
                        .contains(QStringLiteral("heic")));
        // 生产薄壳与纯函数同真值源:canHandle 对 avif 的实际行为一致。
        core::HeifImageSource src;
        QCOMPARE(src.canHandle({}, QStringLiteral("web.avif")),
                 core::heifHasAv1Decoder());
    }

    // F19 §3.2 规则1:options 版本闸三态(三轮审中级项)——v10 之前的
    // heif.dll 分配的 options 更小,写 passthrough 字段即堆越界。
    void optionsVersionGateThreeStates() {
        QVERIFY(!core::heifOptionsAllowPassthrough(false, 12));  // alloc 失败
        QVERIFY(!core::heifOptionsAllowPassthrough(true, 9));    // 旧结构
        QVERIFY(core::heifOptionsAllowPassthrough(true, 10));    // v10 起
        QVERIFY(core::heifOptionsAllowPassthrough(true, 11));
    }

    // R1/T4.2:像素上限纯函数边界——decodePrimary 在 heif_decode_image 之前
    // 用容器声明尺寸调用它,超限拒绝(与 TIFF kMaxDeepPixels 同口径 128MP)。
    // 无超限样张(构造巨幅合法 HEIC 需编码器),纯函数直测边界,生产路径
    // 调用点由代码审查+集成信任(项目先例:SVG svgChooseRasterSize)。
    void pixelLimitBoundary() {
        QVERIFY(core::heifWithinPixelLimit(11585, 11585));    // 134,212,225 ≤ 128MP 上限
        QVERIFY(!core::heifWithinPixelLimit(11586, 11586));   // 134,235,396 > 上限
        QVERIFY(!core::heifWithinPixelLimit(0, 100));
        QVERIFY(!core::heifWithinPixelLimit(100, -1));
        QVERIFY(!core::heifWithinPixelLimit(1u << 30, 1u << 30));   // 溢出防线
    }

    void canHandleByExtensionAndMagic() {
        core::HeifImageSource src;
        // 扩展名分流(magic 为空也认)
        QVERIFY(src.canHandle({}, QStringLiteral("photo.heic")));
        QVERIFY(src.canHandle({}, QStringLiteral("PHOTO.HEIF")));
        QVERIFY(!src.canHandle({}, QStringLiteral("photo.jpg")));
        // ftyp 魔数分流(扩展名不对但字节是 HEIF 容器)
        QFile f(fixturePath("rainbow-451x461.heic"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray magic = f.read(16);
        QVERIFY(src.canHandle(magic, QStringLiteral("renamed.bin")));
    }

    void decodesHevc8bitRainbow() {
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("rainbow-451x461.heic"));
        QVERIFY2(stream != nullptr, "HEVC 样张 open 失败");
        QCOMPARE(stream->size(), QSize(451, 461));
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.size(), QSize(451, 461));
        QVERIFY(!core::isDeepColor(img));            // 8-bit 源走 8-bit 容器
        // rainbow 样张为多色带:网格采样 25 点应出现多种互异颜色——锁
        // 「解码产出真实内容」而非常数/全零缓冲;不钉具体色值与位置
        // (HEVC 有损 + 样张内容细节不属于本源的契约)。
        QSet<QRgb> distinct;
        for (int gy = 0; gy < 5; ++gy)
            for (int gx = 0; gx < 5; ++gx)
                distinct.insert(img.pixel(img.width() * (2 * gx + 1) / 10,
                                          img.height() * (2 * gy + 1) / 10));
        QVERIFY2(distinct.size() >= 5,
                 qPrintable(QStringLiteral("25 点仅 %1 种颜色:疑似常数缓冲")
                                .arg(distinct.size())));
    }

    void decodes16bitUncompressedAsDeepColor() {
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("uncompressed_comp_B16R16G16.heif"));
        QVERIFY2(stream != nullptr, "16-bit 无压缩样张 open 失败");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        // 片H1 核心承诺:>8bit 源直通高位深容器(RGBA64 系),不降 8。
        QVERIFY2(core::isDeepColor(img),
                 qPrintable(QStringLiteral("期望高位深,实得 format=%1")
                                .arg(int(img.format()))));
        // Codex 复核(低):收紧断言——无 alpha 三通道样张应落 RGBX64,
        // 且 X 槽按 16f 约定恒 65535(抓通道错位/alpha 槽漏写)。
        QCOMPARE(img.format(), QImage::Format_RGBX64);
        QVERIFY(img.width() > 0 && img.height() > 0);
        const auto* row = reinterpret_cast<const QRgba64*>(img.constScanLine(0));
        for (int x = 0; x < img.width(); ++x)
            QCOMPARE(row[x].alpha(), quint16(65535));
    }

    // F19 §5.2(片H1 rejectsAvifPrimaryWithoutAv1Decoder 语义反转):
    // AVIF 主项(mif3 容器改名 .heif 走扩展名分流进本源)的 open 行为
    // 跟随解码能力——有 AV1 必须可解(canHandle 之外的兜底面同样受益);
    // 无 AV1 必须拒收让位 registry 回退,不吃死文件(H1 复核原语义)。
    void avifPrimaryFollowsDecoderCapability() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString disguised = QDir(tmp.path()).filePath(QStringLiteral("looks.heif"));
        QVERIFY(QFile::copy(fixturePath("simple_osm_tile_meta.avif"), disguised));
        core::HeifImageSource src;
        auto stream = src.open(disguised);
        if (core::heifHasAv1Decoder()) {
            QVERIFY2(stream != nullptr, "有 AV1 解码器却拒收 AVIF 主项");
            QVERIFY2(!stream->readFrame(0).isNull(),
                     "AVIF 主项 open 成功但解码失败(mif3 低开销容器)");
        } else {
            QVERIFY2(stream == nullptr,
                     "无 AV1 解码器却吃下 AVIF 主项:registry 无法回退");
        }
    }

    // F19 §5.3-4/-7 首行:8bit AVIF 像素真值 + P3 passthrough 贴标——
    // 自造无损张(identity matrix,CICP 12/13/0),四色块精确断言;
    // colorSpace 必须是 DisplayP3(白名单 passthrough 生效,像素为 P3
    // 原值而非 libheif 默认转 sRGB 的结果——转换发生时 (255,0,0) 的 P3
    // 红映射到 sRGB 会溢出钳制,数值必偏)。
    void decodesAvifP3LosslessTruth() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("sdr_p3_lossless.avif"));
        QVERIFY2(stream != nullptr, "P3 无损 AVIF open 失败");
        QCOMPARE(stream->size(), QSize(64, 64));
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.size(), QSize(64, 64));
        QVERIFY(!core::isDeepColor(img));
        QCOMPARE(img.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        QCOMPARE(img.pixelColor(16, 16), QColor(255, 0, 0));
        QCOMPARE(img.pixelColor(48, 16), QColor(0, 255, 0));
        QCOMPARE(img.pixelColor(16, 48), QColor(0, 0, 255));
        QCOMPARE(img.pixelColor(48, 48), QColor(255, 255, 255));
    }

    // F19 §5.3-7(三轮审中级项):白名单判据仅 primaries+transfer 两维,
    // 不同 matrix(BT.601,有损 q85)的 P3+sRGB 同样命中 passthrough。
    void nclxP3MatrixVariantAlsoWhitelisted() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("sdr_p3_m6.avif"));
        QVERIFY2(stream != nullptr, "P3 matrix-6 AVIF open 失败");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        // 有损 + YCbCr 往返:色块中心容差 ±16(取样点距块边界 16px,
        // 无混叠影响)。
        const auto near = [&img](int x, int y, int r, int g, int b) {
            const QColor c = img.pixelColor(x, y);
            return qAbs(c.red() - r) <= 16 && qAbs(c.green() - g) <= 16 &&
                   qAbs(c.blue() - b) <= 16;
        };
        QVERIFY(near(16, 16, 255, 0, 0));
        QVERIFY(near(48, 16, 0, 255, 0));
        QVERIFY(near(16, 48, 0, 0, 255));
        QVERIFY(near(48, 48, 255, 255, 255));
    }

    // F19 §5.3-7:nclx sRGB → 白名单不命中,默认路径(转换等价恒等),
    // 不贴标=默认消费语义。
    void nclxSrgbStaysUntagged() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("colors_sdr_srgb.avif"));
        QVERIFY2(stream != nullptr, "sRGB AVIF open 失败");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QVERIFY2(!img.colorSpace().isValid(),
                 "sRGB nclx 不应贴标(默认消费语义即 sRGB)");
        // 多色采样锁真实内容(先例 rainbow)。
        QSet<QRgb> distinct;
        for (int gy = 0; gy < 5; ++gy)
            for (int gx = 0; gx < 5; ++gx)
                distinct.insert(img.pixel(img.width() * (2 * gx + 1) / 10,
                                          img.height() * (2 * gy + 1) / 10));
        QVERIFY(distinct.size() >= 3);
    }

    // F19 §5.3-6/-7:10bit P3+PQ(HDR)→ 白名单不命中,libheif 默认转
    // sRGB(无 tone-map 的「能看」现状),不贴标;位深走 RGBA64 直通
    // (扩位由解码后 plane 位深驱动,§3.2 规则4)。
    void nclxHdrPqConvertsUntaggedDeep() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("cosmos1650_yuv444_10bpc_p3pq.avif"));
        QVERIFY2(stream != nullptr, "10bit PQ AVIF open 失败");
        QCOMPARE(stream->size(), QSize(1024, 428));
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QVERIFY2(core::isDeepColor(img),
                 qPrintable(QStringLiteral("10bit 源期望高位深,实得 format=%1")
                                .arg(int(img.format()))));
        QCOMPARE(img.format(), QImage::Format_RGBX64);   // 无 alpha → X 槽约定
        QVERIFY2(!img.colorSpace().isValid(), "HDR 转 sRGB 后不应贴源标签");
        const auto* row = reinterpret_cast<const QRgba64*>(img.constScanLine(0));
        for (int x = 0; x < img.width(); x += 64)
            QCOMPARE(row[x].alpha(), quint16(65535));
        // 真实内容:两行网格采样非常数。
        QSet<quint64> distinct;
        for (int gy = 0; gy < 3; ++gy)
            for (int gx = 0; gx < 5; ++gx) {
                const auto* r = reinterpret_cast<const QRgba64*>(
                    img.constScanLine(img.height() * (2 * gy + 1) / 6));
                distinct.insert(quint64(r[img.width() * (2 * gx + 1) / 10]));
            }
        QVERIFY(distinct.size() >= 3);
    }

    // F19 §5.3-7(v4 规则2):ICC(prof)型 AVIF → ICC 权威即开
    // passthrough(nclx 驱动转换不发生,贴 ICC 恒自洽),fromIccProfile
    // 解析成功且不被白名单误标为 DisplayP3。
    void iccProfilePassthroughTagged() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("paris_icc_exif_xmp.avif"));
        QVERIFY2(stream != nullptr, "ICC AVIF open 失败");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QVERIFY2(img.colorSpace().isValid(), "ICC profile 应透传贴标");
        QVERIFY2(img.colorSpace() != QColorSpace(QColorSpace::DisplayP3),
                 "ICC 张不应被 nclx 白名单误标");
    }

    // F19 §5.3-5(二轮审中级项):alpha 三档真值——仅 hasAlphaChannel()
    // 会让「alpha 全不透明的坏解码」假绿;自造无损张钉透明/半透明/
    // 不透明三点数值。
    void decodesAvifAlphaTriLevels() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("alpha_tri_lossless.avif"));
        QVERIFY2(stream != nullptr, "alpha AVIF open 失败");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QVERIFY(img.hasAlphaChannel());
        QCOMPARE(qAlpha(img.pixel(16, 16)), 0);      // 透明块
        QCOMPARE(qAlpha(img.pixel(48, 16)), 128);    // 半透明块
        QCOMPARE(qAlpha(img.pixel(16, 48)), 255);    // 不透明块
        // 不透明块色值保真(α=0 块的 RGB 语义未定义,不断言)。
        QCOMPARE(img.pixel(16, 48) & 0x00FFFFFFu, 0x000000FFu);   // 纯蓝
        QCOMPARE(img.pixel(48, 48) & 0x00FFFFFFu, 0x00FFFFFFu);   // 纯白
    }

    // F19 §5.3-8(片2 实测钉死):colors-animated-8bpc.avif 为 avis 主
    // brand 且**含 pitm**(primary item)——按静态语义必须 open 成功并
    // 解出首帧(动画播放属 F18 管线扩展,非本片目标);纯 sequence 无
    // pitm 的形态样张缺席,README 记缺口。
    void avisWithPrimaryDecodesStill() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("colors-animated-8bpc.avif"));
        QVERIFY2(stream != nullptr, "avis(含 pitm)应按静态 primary 打开");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.size(), QSize(150, 150));
    }

    // F19 §5.3-7:HEIC 路径同步受益锁——rainbow 实测为 ICC(prof)型
    // (colr@354 type=prof),v4 规则2 下 passthrough+贴 ICC,与修正前
    // 行为一致(ICC 路径像素本未被 nclx 转换);断言贴标有效不回归。
    void heicIccPathNotRegressed() {
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("rainbow-451x461.heic"));
        QVERIFY(stream != nullptr);
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QVERIFY2(img.colorSpace().isValid(), "HEIC ICC 贴标回归");
        QVERIFY(img.colorSpace() != QColorSpace(QColorSpace::DisplayP3));
    }

    void rejectsGarbageBytesSafely() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString bad = QDir(tmp.path()).filePath(QStringLiteral("bad.heic"));
        { QFile f(bad); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("not heif at all"); }
        core::HeifImageSource src;
        QVERIFY(src.open(bad) == nullptr);           // 失败返回空,不崩
    }

    void registryRoutesHeicEndToEnd() {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("Heif"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        QVERIFY(ctx.imageSources()->supportedExtensions().contains(QStringLiteral("heic")));
        auto stream = ctx.imageSources()->open(fixturePath("rainbow-451x461.heic"));
        QVERIFY2(stream != nullptr, "registry 未把 .heic 分流到 HEIF 源");
        QVERIFY(!stream->readFrame(0).isNull());
    }

    // F19 §5.4:registry E2E 行为断言(registry open 只返回 IImageStream,
    // 无来源名接口——「整链可用」即目标;「无 AV1 不吃死」已由
    // avifPrimaryFollowsDecoderCapability 单元锁定,此处不重复)。
    void registryRoutesAvifEndToEnd() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("HeifAvif"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        QVERIFY2(ctx.imageSources()->supportedExtensions()
                     .contains(QStringLiteral("avif")),
                 "有 AV1 能力时 registry 聚合扩展名应含 avif(对话框/扫描面)");
        auto stream = ctx.imageSources()->open(fixturePath("sdr_p3_lossless.avif"));
        QVERIFY2(stream != nullptr, "registry 未能端到端打开 .avif");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.size(), QSize(64, 64));
    }
};

QTEST_GUILESS_MAIN(HeifImageSourceTest)
#include "HeifImageSourceTest.moc"
