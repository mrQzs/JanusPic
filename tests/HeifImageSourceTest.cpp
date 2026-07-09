// 片H1:HEIC/HEIF 解码源(libheif + libde265)。
// 样张:tests/fixtures/heif/(来源声明见同目录 README.md)——
//   rainbow-451x461.heic:HEVC 8-bit(iPhone 主流路径的最小代表);
//   uncompressed_comp_B16R16G16.heif:ISO 23001-17 无压缩 16-bit,
//   锁「高位深 → RGBA64 直通」不被降 8。
// 私有源直接实例化(先例 tOpenCvImageSource);registry 级用例锁端到端
// 注册与分流。10/12-bit HEVC 扩位映射无样张,留人工(先例 RAW A6)。

#include "HeifImageSource.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/Precision.h"

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>

using namespace janus;

namespace {

QString fixturePath(const char* name) {
    // 构建树运行:固件按源码树绝对路径定位(CMake 注入 JANUS_TEST_FIXTURES)。
    return QStringLiteral(JANUS_TEST_FIXTURES) + QLatin1Char('/') +
           QLatin1String(name);
}

}  // namespace

class HeifImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QVERIFY2(QFile::exists(fixturePath("rainbow-451x461.heic")),
                 "HEVC 样张缺失(tests/fixtures/heif)");
        QVERIFY2(QFile::exists(fixturePath("uncompressed_comp_B16R16G16.heif")),
                 "16-bit 无压缩样张缺失");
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

    // Codex 复核(中):mif1/msf1 等通用 MIAF brand 可能装着 AVIF(av01)——
    // 当前构建无 AV1 解码器,open() 必须在容器解析后做「主项编码可解」
    // 检查并返回 nullptr,让 registry 有机会回退其他源;否则 HeifStream
    // 被吃下,readFrame 恒空,文件被本源锁死。样张:libheif tests/data 的
    // AVIF 改扩展名走进本源(模拟 mif1 容器场景)。
    void rejectsAvifPrimaryWithoutAv1Decoder() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString disguised = QDir(tmp.path()).filePath(QStringLiteral("looks.heif"));
        QVERIFY(QFile::copy(fixturePath("simple_osm_tile_meta.avif"), disguised));
        core::HeifImageSource src;
        QVERIFY2(src.open(disguised) == nullptr,
                 "无 AV1 解码器却吃下 AVIF 主项:registry 无法回退");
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
};

QTEST_GUILESS_MAIN(HeifImageSourceTest)
#include "HeifImageSourceTest.moc"
