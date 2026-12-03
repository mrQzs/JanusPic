#include "ColorAdjustEngine.h"

#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/Precision.h"
#include "janus/core/QuickSaver.h"
#include "janus/core/SafeSaver.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageWriter>
#include <QTemporaryDir>

#include <vector>

using namespace janus;

// 16i 端到端验收(A1 验收标准 1 的自动化形态):
// 16-bit TIFF 开图 → 调色极端 S 曲线 → 导出 16-bit PNG,输出无 8-bit 色带。
// 色带检测:4096-bin 直方图覆盖率——8-bit 管线输出仅 ≤256 个可能值
// (非零 bin ≤256/4096≈6%),16-bit 管线在曲线值域内近乎全亮;
// 用「同图 8-bit 处理」作对照,断言 deep 覆盖 > shallow 覆盖 ×3。
class DeepPipelineE2ETest : public QObject {
    Q_OBJECT

    static int nonZeroBins4096(const QImage& img) {
        const QImage cmp = img.convertToFormat(QImage::Format_RGBA64);
        std::vector<int> bins(4096, 0);
        for (int y = 0; y < cmp.height(); ++y) {
            const auto* row = reinterpret_cast<const QRgba64*>(cmp.constScanLine(y));
            for (int x = 0; x < cmp.width(); ++x) ++bins[row[x].red() >> 4];
        }
        int nonZero = 0;
        for (int b : bins) nonZero += (b != 0) ? 1 : 0;
        return nonZero;
    }

    static QImage makeGradient16() {
        QImage gradient(4096, 4, QImage::Format_RGBX64);
        for (int y = 0; y < 4; ++y) {
            auto* row = reinterpret_cast<QRgba64*>(gradient.scanLine(y));
            for (int x = 0; x < 4096; ++x) {
                const quint16 v = quint16(x * 16);
                row[x] = qRgba64(v, v, v, 65535);
            }
        }
        return gradient;
    }

    // 开图 → 极端 S 曲线 → PNG16 → 读回 → 覆盖率对照断言(载体无关的共享主链)。
    void runCurveToPngPipeline(const QString& srcPath, const QString& cfgKey) {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), cfgKey);
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        auto stream = ctx.imageSources()->open(srcPath);
        QVERIFY(stream);
        const QImage opened = stream->readFrame(0);
        QVERIFY(!opened.isNull());
        QVERIFY2(core::isDeepColor(opened),
                 qPrintable(QStringLiteral("format=%1").arg(int(opened.format()))));

        color_adjust::Params p;
        p.curveRgb = {QPointF(0, 0), QPointF(0.2, 0.05),
                      QPointF(0.8, 0.95), QPointF(1, 1)};
        const QImage adjusted = color_adjust::apply(opened, p);
        QVERIFY(core::isDeepColor(adjusted));

        const QString saved = core::QuickSaver::save(
            adjusted, QFileInfo(srcPath).absolutePath(),
            QStringLiteral("out16"), QStringLiteral("png"));
        QVERIFY(!saved.isEmpty());
        QImage reloaded(saved);
        QVERIFY(!reloaded.isNull());
        QVERIFY(core::isDeepColor(reloaded));   // PNG16 落盘位深保持

        const int deepBins = nonZeroBins4096(reloaded);
        const QImage shallowIn = opened.convertToFormat(QImage::Format_ARGB32);
        const QImage shallowOut = color_adjust::apply(shallowIn, p);
        const int shallowBins = nonZeroBins4096(shallowOut);
        qInfo("16i 端到端覆盖率(%s): deep=%d/4096 shallow=%d/4096",
              qPrintable(cfgKey), deepBins, shallowBins);
        QVERIFY2(shallowBins <= 256, qPrintable(QString::number(shallowBins)));
        QVERIFY2(deepBins > shallowBins * 3,
                 qPrintable(QStringLiteral("deep=%1 shallow=%2")
                                .arg(deepBins).arg(shallowBins)));
        QVERIFY(deepBins > 1000);   // 绝对下限:值域大面积连续覆盖
    }

private slots:
    void sixteenBitPngThroughExtremeCurveHasNoBanding() {
        // 主 E2E 载体用 PNG16:Qt 原生路径(16c 已固化),无构建矩阵依赖。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString pngPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("grad16.png"));
        {
            QImageWriter writer(pngPath, "png");
            QVERIFY(writer.write(makeGradient16()));
        }
        runCurveToPngPipeline(pngPath, QStringLiteral("DeepE2EPng"));
    }

    void sixteenBitTiffThroughExtremeCurveToPng16HasNoBanding() {
        // TIFF 载体(16i Codex 复核:JANUS_HAS_TIFF=OFF 构建下 Qt tiff
        // handler 的高位深行为未实测——运行时探测,无 TiffImageSource 且
        // 读回非 deep 时跳过,主链路已由 PNG16 用例覆盖)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString tiffPath = dir.absoluteFilePath(QStringLiteral("grad16.tif"));
        {
            QImageWriter writer(tiffPath, "tiff");
            QVERIFY(writer.write(makeGradient16()));
        }
        base::ConfigStore probeCfg(QStringLiteral("JanusPicTest"),
                                   QStringLiteral("DeepE2EProbe"));
        core::CoreContext probe(&base::Logger::instance(), &probeCfg);
        probe.registerBuiltinImageSources();
        const bool hasTiffSource =
            probe.imageSources()->sourceNames().contains(QStringLiteral("TiffImageSource"));
        if (!hasTiffSource) {
            auto s = probe.imageSources()->open(tiffPath);
            if (!s || !core::isDeepColor(s->readFrame(0)))
                QSKIP("无 TiffImageSource 且 Qt tiff handler 未保高位深——主链路由 PNG16 用例覆盖");
        }
        runCurveToPngPipeline(tiffPath, QStringLiteral("DeepE2ETiff"));
    }

    void safeSaverRoundTripsSixteenBitPng() {
        // 16i Codex 复核:SafeSaver 高位深落盘(EraseAll → PNG16)往返保真。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage img(8, 8, QImage::Format_RGBA64);
        img.fill(Qt::black);
        reinterpret_cast<QRgba64*>(img.scanLine(2))[5] = qRgba64(51500, 1000, 65534, 65535);
        const QString target = QDir(tmp.path()).absoluteFilePath(QStringLiteral("safe16.png"));
        const auto result = core::SafeSaver::save(
            img, QString(), target, core::SafeSaver::Strategy::EraseAll);
        QVERIFY(result != core::SafeSaver::Result::Failed);
        const QImage back = QImage(target).convertToFormat(QImage::Format_RGBA64);
        QCOMPARE(reinterpret_cast<const QRgba64*>(back.constScanLine(2))[5].red(),
                 quint16(51500));
    }

    void quickSaverRoundTripsSixteenBitPng() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage img(8, 8, QImage::Format_RGBA64);
        img.fill(Qt::black);
        reinterpret_cast<QRgba64*>(img.scanLine(3))[4] = qRgba64(51500, 1000, 65534, 65535);
        const QString saved = core::QuickSaver::save(
            img, tmp.path(), QStringLiteral("rt16"), QStringLiteral("png"));
        QVERIFY(!saved.isEmpty());
        const QImage back = QImage(saved).convertToFormat(QImage::Format_RGBA64);
        const QRgba64 px = reinterpret_cast<const QRgba64*>(back.constScanLine(3))[4];
        QCOMPARE(px.red(), quint16(51500));    // 非 257 倍数:真 16-bit 落盘
        QCOMPARE(px.blue(), quint16(65534));
    }

    void quickSaverTiff16RoundTrip() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage img(6, 6, QImage::Format_RGBX64);
        img.fill(Qt::black);
        reinterpret_cast<QRgba64*>(img.scanLine(2))[2] = qRgba64(33333, 22222, 11111, 65535);
        const QString saved = core::QuickSaver::save(
            img, tmp.path(), QStringLiteral("rt16t"), QStringLiteral("tif"));
        QVERIFY(!saved.isEmpty());
        const QImage back = QImage(saved).convertToFormat(QImage::Format_RGBA64);
        QCOMPARE(reinterpret_cast<const QRgba64*>(back.constScanLine(2))[2].red(),
                 quint16(33333));
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(DeepPipelineE2E) {
    QCoreApplication app(argc, argv);
    DeepPipelineE2ETest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "DeepPipelineE2ETest.moc"
