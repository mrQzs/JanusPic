#include "ColorAdjustEngine.h"

#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/Precision.h"
#include "janus/core/QuickSaver.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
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

private slots:
    void sixteenBitTiffThroughExtremeCurveToPng16HasNoBanding() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());

        // 1) 程序生成 16-bit 灰渐变 TIFF(4096 级,值域全覆盖)。
        QImage gradient(4096, 4, QImage::Format_RGBX64);
        for (int y = 0; y < 4; ++y) {
            auto* row = reinterpret_cast<QRgba64*>(gradient.scanLine(y));
            for (int x = 0; x < 4096; ++x) {
                const quint16 v = quint16(x * 16);
                row[x] = qRgba64(v, v, v, 65535);
            }
        }
        const QString tiffPath = dir.absoluteFilePath(QStringLiteral("grad16.tif"));
        {
            QImageWriter writer(tiffPath, "tiff");
            QVERIFY(writer.write(gradient));
        }

        // 2) 经源注册表开图(TiffImageSource 直读或 Qt handler,都应高位深)。
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("DeepE2E"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        auto stream = ctx.imageSources()->open(tiffPath);
        QVERIFY(stream);
        const QImage opened = stream->readFrame(0);
        QVERIFY(!opened.isNull());
        QVERIFY2(core::isDeepColor(opened),
                 qPrintable(QStringLiteral("format=%1").arg(int(opened.format()))));

        // 3) 极端 S 曲线调色(色带最敏感的操作)。
        color_adjust::Params p;
        p.curveRgb = {QPointF(0, 0), QPointF(0.2, 0.05),
                      QPointF(0.8, 0.95), QPointF(1, 1)};
        const QImage adjusted = color_adjust::apply(opened, p);
        QVERIFY(core::isDeepColor(adjusted));

        // 4) 快速另存为 16-bit PNG 并读回。
        const QString saved = core::QuickSaver::save(
            adjusted, dir.absolutePath(), QStringLiteral("out16"), QStringLiteral("png"));
        QVERIFY(!saved.isEmpty());
        QImage reloaded(saved);
        QVERIFY(!reloaded.isNull());
        QVERIFY(core::isDeepColor(reloaded));   // PNG16 落盘位深保持

        // 5) 色带断言:deep 管线的直方图覆盖对照 8-bit 管线 ×3 以上。
        const int deepBins = nonZeroBins4096(reloaded);
        const QImage shallowIn = opened.convertToFormat(QImage::Format_ARGB32);
        const QImage shallowOut = color_adjust::apply(shallowIn, p);
        const int shallowBins = nonZeroBins4096(shallowOut);
        qInfo("16i 端到端覆盖率: deep=%d/4096 shallow=%d/4096", deepBins, shallowBins);
        QVERIFY2(shallowBins <= 256, qPrintable(QString::number(shallowBins)));
        QVERIFY2(deepBins > shallowBins * 3,
                 qPrintable(QStringLiteral("deep=%1 shallow=%2")
                                .arg(deepBins).arg(shallowBins)));
        QVERIFY(deepBins > 1000);   // 绝对下限:值域大面积连续覆盖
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

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    DeepPipelineE2ETest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "DeepPipelineE2ETest.moc"
