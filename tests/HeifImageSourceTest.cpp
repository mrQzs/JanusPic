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
#include <QColorTransform>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QtEndian>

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

// 完整 ftyp:[size]['ftyp'][major][minor=0][compat...](F19 复核低1:
// avif 可只出现在 compatible_brands)。
QByteArray ftypMagicWithCompat(const char* major,
                               std::initializer_list<const char*> compats) {
    QByteArray m(16 + int(compats.size()) * 4, '\0');
    const quint32 size = quint32(m.size());
    qToBigEndian(size, reinterpret_cast<uchar*>(m.data()));
    std::memcpy(m.data() + 4, "ftyp", 4);
    std::memcpy(m.data() + 8, major, 4);
    int off = 16;
    for (const char* c : compats) { std::memcpy(m.data() + off, c, 4); off += 4; }
    return m;
}

// 样张自证:从 AVIF 字节流抽 colr(prof)box 内的 raw ICC——测试与
// 实现各自独立解析同一 ICC,断言贴标身份而不硬编码 profile 参数
// (F19 复核中4:证明 ICC 贴标真的来自样张 ICC)。
QByteArray extractIccFromColr(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QByteArray all = f.readAll();
    const int idx = all.indexOf(QByteArrayLiteral("colrprof"));
    if (idx < 4) return {};
    const quint32 boxSize = qFromBigEndian<quint32>(
        reinterpret_cast<const uchar*>(all.constData() + idx - 4));
    const int iccLen = int(boxSize) - 12;   // [size][colr][prof] 头共 12 字节
    if (iccLen <= 0 || idx + 8 + iccLen > all.size()) return {};
    return all.mid(idx + 8, iccLen);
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
                              "sdr_p3_midtone_lossless.avif",
                              "deep10_lossless.avif",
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
        // F19 复核(低1):avif 仅出现在 compatible_brands(major 为其他
        // 合法品牌)也须认领;compat 中的 HEVC 系 brand 恒认。
        const QByteArray compatAvif =
            ftypMagicWithCompat("isom", {"avif"});
        QVERIFY(core::heifAcceptsMagic(compatAvif, true));
        QVERIFY(!core::heifAcceptsMagic(compatAvif, false));
        const QByteArray compatMif1 =
            ftypMagicWithCompat("isom", {"avif", "mif1"});
        for (bool hasAv1 : {true, false})
            QVERIFY(core::heifAcceptsMagic(compatMif1, hasAv1));
        QVERIFY(!core::heifAcceptsMagic(ftypMagicWithCompat("isom", {"mp41"}),
                                        true));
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
    // 用容器声明尺寸调用它，按 20Bpp+常驻压缩字节拒绝超限。
    // 无超限样张(构造巨幅合法 HEIC 需编码器),纯函数直测边界,生产路径
    // 调用点由代码审查+集成信任(项目先例:SVG svgChooseRasterSize)。
    void pixelLimitBoundary() {
        QVERIFY(core::heifWithinPixelLimit(8192, 6553));      // 53,682,176 ≤ 上限
        QVERIFY(!core::heifWithinPixelLimit(8192, 6554));     // 53,690,368 > 上限
        QVERIFY(core::heifWithinPixelLimit(8000, 6000, 100LL << 20));
        QVERIFY(!core::heifWithinPixelLimit(8000, 6000, 120LL << 20));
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
        QCOMPARE(img.format(), QImage::Format_RGB32);   // 复核低2:锁格式契约
        QCOMPARE(img.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        QCOMPARE(img.pixelColor(16, 16), QColor(255, 0, 0));
        QCOMPARE(img.pixelColor(48, 16), QColor(0, 255, 0));
        QCOMPARE(img.pixelColor(16, 48), QColor(0, 0, 255));
        QCOMPARE(img.pixelColor(48, 48), QColor(255, 255, 255));
    }

    // F19 复核修正(中2):饱和原色 P3→sRGB 转换后钳制可能回到同值,
    // 上一用例对「先转 sRGB 再贴 P3」的旧缺陷无区分力——中间色版本:
    // 断言像素为 P3 原值,并以 QColorTransform 护卫「若转换发生数值必变」
    // (用例自证区分力,不依赖硬编码转换值)。
    void nclxP3MidtonePixelsProvePassthrough() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("sdr_p3_midtone_lossless.avif"));
        QVERIFY2(stream != nullptr, "P3 中间色无损 AVIF open 失败");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.colorSpace(), QColorSpace(QColorSpace::DisplayP3));
        const QColorTransform p3ToSrgb =
            QColorSpace(QColorSpace::DisplayP3)
                .transformationToColorSpace(QColorSpace(QColorSpace::SRgb));
        const struct { int x, y, r, g, b; } kBlocks[] = {
            {16, 16, 200, 80, 40}, {48, 16, 80, 160, 60}, {16, 48, 60, 90, 180}};
        for (const auto& blk : kBlocks) {
            const QColor original(blk.r, blk.g, blk.b);
            QCOMPARE(img.pixelColor(blk.x, blk.y), original);   // 原值=未被转换
            const QColor converted = p3ToSrgb.map(original);
            QVERIFY2(converted != original,
                     "护卫断言失效:该中间色对 P3→sRGB 转换不敏感,"
                     "样张失去区分力,须换色值");
        }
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
        // 真实内容 + 扩位发生(复核中3):采样非常数,且亮部分量须过半
        // 量程——10bit 值未扩位恒 ≤1023,此断言必抓(天空亮云保证亮部)。
        QSet<quint64> distinct;
        quint16 maxComp = 0;
        for (int gy = 0; gy < 3; ++gy)
            for (int gx = 0; gx < 5; ++gx) {
                const auto* r = reinterpret_cast<const QRgba64*>(
                    img.constScanLine(img.height() * (2 * gy + 1) / 6));
                const QRgba64 px = r[img.width() * (2 * gx + 1) / 10];
                distinct.insert(quint64(px));
                maxComp = qMax(maxComp, qMax(px.red(),
                                             qMax(px.green(), px.blue())));
            }
        QVERIFY(distinct.size() >= 3);
        QVERIFY2(maxComp >= 32768,
                 qPrintable(QStringLiteral("亮部分量 %1 未过半量程:疑似"
                                           "10bit 值未扩位").arg(maxComp)));
    }

    // F19 复核修正(中3):10bit **无损**真值——四块已知色经 8→10bit
    // 编码器映射(bit-replication 或 round(v*1023/255),两者差 ≤1)再由
    // 本源扩位到 16bit,期望 ≈ v*257(±200 容差覆盖两种编码器口径与
    // YCbCr 无损往返);未扩位(≤1023)/重复扩位必挂。白块满量程精确。
    void avifDeep10LosslessTruth() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("deep10_lossless.avif"));
        QVERIFY2(stream != nullptr, "10bit 无损 AVIF open 失败");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.format(), QImage::Format_RGBX64);
        const auto pixel = [&img](int x, int y) {
            return reinterpret_cast<const QRgba64*>(img.constScanLine(y))[x];
        };
        const auto near16 = [](quint16 got, int v8) {
            return qAbs(int(got) - v8 * 257) <= 200;
        };
        const struct { int x, y, r, g, b; } kBlocks[] = {
            {16, 16, 200, 80, 40}, {48, 16, 80, 160, 60}, {16, 48, 60, 90, 180}};
        for (const auto& blk : kBlocks) {
            const QRgba64 px = pixel(blk.x, blk.y);
            QVERIFY2(near16(px.red(), blk.r) && near16(px.green(), blk.g) &&
                         near16(px.blue(), blk.b),
                     qPrintable(QStringLiteral("(%1,%2) 实得 %3/%4/%5,期望"
                                               "≈%6/%7/%8×257")
                                    .arg(blk.x).arg(blk.y)
                                    .arg(px.red()).arg(px.green()).arg(px.blue())
                                    .arg(blk.r).arg(blk.g).arg(blk.b)));
        }
        const QRgba64 white = pixel(48, 48);
        QCOMPARE(white.red(), quint16(65535));
        QCOMPARE(white.green(), quint16(65535));
        QCOMPARE(white.blue(), quint16(65535));
    }

    // F19 §5.3-7(v4 规则2)+ 复核中4:ICC(prof)型 AVIF → ICC 可用
    // 即开 passthrough,贴标**身份自证**——测试独立从样张字节抽 colr
    // prof 的 raw ICC 解析,断言与实现贴出的 colorSpace 全等(证明标签
    // 真的来自该 ICC,而非白名单误标或旧 handle 贴标路径)。
    void iccProfilePassthroughTagged() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        const QByteArray icc = extractIccFromColr(fixturePath("paris_icc_exif_xmp.avif"));
        QVERIFY2(!icc.isEmpty(), "样张 colr(prof) 抽取失败:样张结构变了?");
        const QColorSpace expected = QColorSpace::fromIccProfile(icc);
        QVERIFY2(expected.isValid(), "样张 ICC 应可被 Qt 解析(前置)");
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("paris_icc_exif_xmp.avif"));
        QVERIFY2(stream != nullptr, "ICC AVIF open 失败");
        const QImage img = stream->readFrame(0);
        QVERIFY(!img.isNull());
        QCOMPARE(img.colorSpace(), expected);   // 身份全等,非仅 isValid
        QVERIFY2(img.colorSpace() != QColorSpace(QColorSpace::DisplayP3),
                 "ICC 张不应被 nclx 白名单误标");
    }

    // F19 复核修正(中1):colr 声明 prof 但 ICC 坏档(签名区破坏,
    // fromIccProfile 必败)→ 不得开 passthrough(否则「源色域像素+无
    // 标签」错配);paris 无 nclx → 走默认路径:解码成功、不贴标、不崩。
    void brokenIccFallsBackToDefault() {
        if (!core::heifHasAv1Decoder()) QSKIP("无 AV1 解码器(旧 3rdparty)");
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString broken = QDir(tmp.path()).filePath(QStringLiteral("broken-icc.avif"));
        QVERIFY(QFile::copy(fixturePath("paris_icc_exif_xmp.avif"), broken));
        {
            QFile f(broken);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QByteArray all = f.readAll();
            const int idx = all.indexOf(QByteArrayLiteral("colrprof"));
            QVERIFY2(idx >= 4, "样张无 colr(prof):前置失效");
            // 破坏 ICC 头 64 字节('acsp' 签名在 profile 偏移 36,必毁)。
            for (int i = 0; i < 64 && idx + 8 + i < all.size(); ++i)
                all[idx + 8 + i] = char(0xFF);
            f.seek(0); f.write(all); f.close();
        }
        core::HeifImageSource src;
        auto stream = src.open(broken);
        QVERIFY2(stream != nullptr, "坏 ICC 不应影响容器打开");
        const QImage img = stream->readFrame(0);
        QVERIFY2(!img.isNull(), "坏 ICC 不应影响像素解码");
        QVERIFY2(!img.colorSpace().isValid(),
                 "坏 ICC 应回退默认路径不贴标(错贴=二次解释)");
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

    void readFrameScaledPreservesColorSpaceAndDeepColor() {
        core::HeifImageSource src;
        auto stream = src.open(fixturePath("rainbow-451x461.heic"));
        QVERIFY(stream != nullptr);
        const QImage scaled = stream->readFrameScaled(0, QSize(128, 128));
        QVERIFY(!scaled.isNull());
        QVERIFY(scaled.width() <= 128 && scaled.height() <= 128);
        QVERIFY2(scaled.colorSpace().isValid(), "Scaled HEIC must preserve ICC colorSpace");
        QVERIFY(stream->readFrameScaled(1, QSize(64, 64)).isNull());

        auto deepStream = src.open(fixturePath("uncompressed_comp_B16R16G16.heif"));
        QVERIFY(deepStream != nullptr);
        const QSize fullSz = deepStream->size();
        const QImage deepScaled = deepStream->readFrameScaled(
            0, QSize(std::max(1, fullSz.width() / 2), std::max(1, fullSz.height() / 2)));
        QVERIFY(!deepScaled.isNull());
        QVERIFY(core::isDeepColor(deepScaled));
    }
};

QTEST_GUILESS_MAIN(HeifImageSourceTest)
#include "HeifImageSourceTest.moc"
