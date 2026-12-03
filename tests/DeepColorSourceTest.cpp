#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/Precision.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QImageWriter>
#include <QTemporaryDir>

using namespace janus;

// 16c:高位深源行为固化(设计 D2/D6 关联)。
// 1) Qt 原生 PNG16 路径保持 >8bpc 进内存(防 Qt 升级回归);
// 2) 端到端保真:无论注册表最终由哪个源接手(OpenCV 兜底经独立修复后
//    对 16-bit 彩图亦直通高位深),PNG16 开图必须 isDeepColor 且像素值
//    位级保真(值取非 257 倍数,8 升 16 的假深度必被识破)——覆盖
//    Codex 设计审核高风险 5「16-bit 图不被静默降 8」的实质诉求。
class DeepColorSourceTest : public QObject {
    Q_OBJECT

    static QImage openFrame(const QString& path, const QString& cfgKey) {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), cfgKey);
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        auto stream = ctx.imageSources()->open(path);
        if (!stream) return {};
        return stream->readFrame(0);
    }

    static QString writePng(const QDir& dir, const QString& name, const QImage& img) {
        const QString path = dir.absoluteFilePath(name);
        QImageWriter writer(path, "png");
        if (!writer.write(img)) return {};
        return path;
    }

private slots:
    void pngSixteenBitRgbStaysDeep() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage src(8, 6, QImage::Format_RGBX64);
        src.fill(Qt::black);
        auto* row = reinterpret_cast<QRgba64*>(src.scanLine(2));
        row[3] = qRgba64(51400, 1000, 65534, 65535);  // 非 257 倍数:真 16-bit 证据
        const QString path = writePng(QDir(tmp.path()), QStringLiteral("rgb16.png"), src);
        QVERIFY(!path.isEmpty());

        const QImage frame = openFrame(path, QStringLiteral("DeepPngRgb"));
        QVERIFY(!frame.isNull());
        QVERIFY(core::isDeepColor(frame));
        const QImage cmp = frame.convertToFormat(QImage::Format_RGBA64);
        const QRgba64 px = reinterpret_cast<const QRgba64*>(cmp.constScanLine(2))[3];
        QCOMPARE(px.red(), quint16(51400));
        QCOMPARE(px.green(), quint16(1000));
        QCOMPARE(px.blue(), quint16(65534));
    }

    void pngSixteenBitGrayStaysDeep() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage src(8, 6, QImage::Format_Grayscale16);
        src.fill(Qt::black);
        reinterpret_cast<quint16*>(src.scanLine(1))[4] = 33333;
        const QString path = writePng(QDir(tmp.path()), QStringLiteral("gray16.png"), src);
        QVERIFY(!path.isEmpty());

        const QImage frame = openFrame(path, QStringLiteral("DeepPngGray"));
        QVERIFY(!frame.isNull());
        QVERIFY(core::isDeepColor(frame));
        const QImage cmp = frame.convertToFormat(QImage::Format_Grayscale16);
        QCOMPARE(reinterpret_cast<const quint16*>(cmp.constScanLine(1))[4], quint16(33333));
    }

    void pngEightBitStaysShallow() {
        // 基线反证:8-bit 源不被误升,workingFormat 仍 ARGB32(D2 零开销承诺)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage src(8, 6, QImage::Format_ARGB32);
        src.fill(QColor(10, 20, 30));
        const QString path = writePng(QDir(tmp.path()), QStringLiteral("rgb8.png"), src);
        QVERIFY(!path.isEmpty());

        const QImage frame = openFrame(path, QStringLiteral("DeepPng8"));
        QVERIFY(!frame.isNull());
        QVERIFY(!core::isDeepColor(frame));
        QCOMPARE(core::workingFormatFor(frame), QImage::Format_ARGB32);
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(DeepColorSource) {
    QCoreApplication app(argc, argv);
    DeepColorSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "DeepColorSourceTest.moc"
