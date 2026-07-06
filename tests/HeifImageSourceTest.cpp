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
