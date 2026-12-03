// R1/T6.4:TiffImageSource 32F float 直读——经 CoreContext 内建 registry
// 的 E2E(设计 §2.4:TIFF 在 registry 里到不了 WIC,专用源内承接是唯一
// 直通路径;OpenCV 时代该契约仅直接实例化可达,本片升为端到端)。
// 样张:tests/fixtures/float-tiff/(tifffile 预生成入库,32×32/16×16
// 数 KB;生成参数见 T6.4 提交信息),断言真值由生成器侧计算硬编码。
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"

#include <QtTest>

#include <QDir>
#include <QFileInfo>
#include <QImage>

namespace {

QString fixturePath(const QString& name) {
    return QFileInfo(QStringLiteral(__FILE__))
        .dir()
        .absoluteFilePath(QStringLiteral("fixtures/float-tiff/") + name);
}

int gray(const QImage& img, int x, int y) {
    return qGray(img.pixelColor(x, y).rgb());
}

}  // namespace

class TiffFloatE2ETest : public QObject {
    Q_OBJECT

    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;

private slots:
    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"),
                                             QStringLiteral("TiffFloatE2E"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(),
                                             m_cfg);
        m_ctx->registerBuiltinImageSources();
    }
    void cleanupTestCase() {
        delete m_ctx;
        delete m_cfg;
    }

    // 32F 灰度任意值域(-50..1200,strip 组织):有限 min/max 拉伸。
    // 此前该图经 registry 打不开(tryDecodeDeep 拒 32F,TIFFReadRGBAImage
    // 拒 32-bit 样本→空帧错误态)——本用例即「直通此前不可达」的锁定。
    void grayAnyRangeStretchViaRegistry() {
        auto stream = m_ctx->imageSources()->open(fixturePath(
            QStringLiteral("f32_gray_range.tif")));
        QVERIFY2(stream != nullptr, "32F TIFF 读头应可开(专用源)");
        QCOMPARE(stream->size(), QSize(32, 32));
        const QImage got = stream->readFrame(0);
        QVERIFY2(!got.isNull(), "float 直读分支应出帧(此前为空帧错误态)");
        QCOMPARE(got.format(), QImage::Format_Grayscale8);
        QCOMPARE(gray(got, 0, 0), 0);        // -50 → min
        QCOMPARE(got.width(), 32);
        QVERIFY(qAbs(gray(got, 31, 31) - 255) <= 1);   // 1200 → max
        QVERIFY(qAbs(gray(got, 16, 16) - 132) <= 1);   // 595.161(生成器真值)
    }

    // NaN/±Inf(科研 nodata):掩码排除统计,显式夹端点(G 批次语义)。
    void grayNodataClampedToEndpoints() {
        auto stream = m_ctx->imageSources()->open(fixturePath(
            QStringLiteral("f32_gray_nodata.tif")));
        QVERIFY(stream != nullptr);
        const QImage got = stream->readFrame(0);
        QVERIFY(!got.isNull());
        // (0,0)=NaN→有限min;(0,1)=+Inf→有限max;(0,2)=−Inf→有限min;
        // (0,3)=-46.334 恰为有限 min。
        QCOMPARE(gray(got, 0, 0), 0);
        QVERIFY(qAbs(gray(got, 1, 0) - 255) <= 1);
        QCOMPARE(gray(got, 2, 0), 0);
        QCOMPARE(gray(got, 3, 0), 0);
    }

    // 32F RGB [0,1](rng(42) 随机):绝对亮度映射(×255,不拉伸)。
    void rgb01AbsoluteMapping() {
        auto stream = m_ctx->imageSources()->open(fixturePath(
            QStringLiteral("f32_rgb01.tif")));
        QVERIFY(stream != nullptr);
        const QImage got = stream->readFrame(0);
        QVERIFY(!got.isNull());
        QCOMPARE(got.format(), QImage::Format_RGB888);
        const QColor c0 = got.pixelColor(0, 0);      // 生成器真值 (23,197,167)
        QVERIFY2(qAbs(c0.red() - 23) <= 1 && qAbs(c0.green() - 197) <= 1 &&
                     qAbs(c0.blue() - 167) <= 1,
                 qPrintable(c0.name()));
        const QColor c1 = got.pixelColor(16, 16);    // (162,81,210)
        QVERIFY2(qAbs(c1.red() - 162) <= 1 && qAbs(c1.green() - 81) <= 1 &&
                     qAbs(c1.blue() - 210) <= 1,
                 qPrintable(c1.name()));
    }

    // 32F RGBA 混值域(RGB 1000..2000 + alpha 0/1,spp=4):统计仅颜色
    // 通道(alpha=0/1 不得把 min 拉到 0),alpha 独立 [0,1]→[0,255]。
    void rgbaAlphaSemantics() {
        auto stream = m_ctx->imageSources()->open(fixturePath(
            QStringLiteral("f32_rgba_mixed.tif")));
        QVERIFY(stream != nullptr);
        const QImage got = stream->readFrame(0);
        QVERIFY(!got.isNull());
        QCOMPARE(got.format(), QImage::Format_RGBA8888);
        const QColor c0 = got.pixelColor(0, 0);      // RGB→(0,0,1) alpha=0
        QVERIFY2(qAbs(c0.red() - 0) <= 1 && qAbs(c0.blue() - 1) <= 1,
                 qPrintable(c0.name()));
        QCOMPARE(c0.alpha(), 0);                     // 上半 alpha=0.0
        const QColor c1 = got.pixelColor(15, 15);    // RGB→(254,255,255) alpha=1
        QVERIFY(qAbs(c1.red() - 254) <= 1 && qAbs(c1.green() - 255) <= 1);
        QCOMPARE(c1.alpha(), 255);                   // 下半 alpha=1.0
    }

    // tile 组织(16×16 tile):与 strip 同语义(两遍读的 tile 边缘/padding
    // 不得进统计)。
    void grayTiledSameSemantics() {
        auto stream = m_ctx->imageSources()->open(fixturePath(
            QStringLiteral("f32_gray_tiled.tif")));
        QVERIFY(stream != nullptr);
        const QImage got = stream->readFrame(0);
        QVERIFY(!got.isNull());
        QCOMPARE(got.format(), QImage::Format_Grayscale8);
        QCOMPARE(gray(got, 0, 0), 0);
        QVERIFY(qAbs(gray(got, 31, 31) - 255) <= 1);
    }

    // T6.4 Codex 复核(高)回归:畸形 tag 声明巨大 TileWidth/TileLength
    // (65536×65536,TIFFTileSize 报 17GB)——tile 声明不受图尺寸 clamp
    // (RowsPerStrip 巨值会被 libtiff 钳到 height,实测正常解出,strip
    // 形态有内建防线),块级上限须在分配前拒绝,不 bad_alloc 不 OOM
    // (fixture 由合法 tiled 样张手改 tag 322/323 而来)。
    void hugeTileTagRejectedBeforeAllocation() {
        auto stream = m_ctx->imageSources()->open(fixturePath(
            QStringLiteral("f32_gray_hugetile.tif")));
        QVERIFY2(stream != nullptr, "读头(仅维度)应可开");
        QVERIFY2(stream->readFrame(0).isNull(),
                 "巨型 tile 声明须分配前拒绝(空帧错误态,而非 OOM)");
    }

    // planar(白名单外):回退降 8 路径对 32F 同样无能——行为与现状一致
    // (open 读头成功、readFrame 空帧走错误态),不崩、不劣化。
    void planarFallsBackWithoutRegression() {
        auto stream = m_ctx->imageSources()->open(fixturePath(
            QStringLiteral("f32_rgb_planar.tif")));
        QVERIFY2(stream != nullptr, "读头(仅维度)应可开");
        QVERIFY2(stream->readFrame(0).isNull(),
                 "planar 32F 不进白名单:维持现状空帧(错误态),不静默错值");
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(TiffFloatE2E, TiffFloatE2ETest)
#include "TiffFloatE2ETest.moc"
