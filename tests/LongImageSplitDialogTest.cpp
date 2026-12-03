// 片H2(F09/P26) 长图分割对话框:策略/参数→切片数、QuickSaver 批量导出(数量/尺寸/命名/格式)。
// 直接编译对话框 + 引擎源(插件私有),链 janus-core 取 QuickSaver。offscreen。

#include "LongImageSplitDialog.h"
#include "SliceEngine.h"

#include <QPushButton>
#include <QSlider>
#include <QtTest>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QImage>
#include <QSpinBox>
#include <QTemporaryDir>

using namespace janus::longsplit;

namespace {

// 竖长图:上半红、下半蓝,便于校验切片取像正确。
QImage tallImage(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            img.setPixelColor(x, y, y < h / 2 ? Qt::red : Qt::blue);
    return img;
}

}  // namespace

class LongImageSplitDialogTest : public QObject {
    Q_OBJECT
private slots:
    void defaultStrategyIsEqualThreeParts() {
        LongImageSplitDialog dlg(tallImage(40, 100), QStringLiteral("t"));
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("lsStrategyEqual"))->isChecked());
        QCOMPARE(dlg.findChild<QSlider*>(QStringLiteral("lsParam"))->value(), 3);
        QCOMPARE(dlg.sliceCountForTest(), 3);
    }

    void equalExportWritesAllSlices() {
        LongImageSplitDialog dlg(tallImage(40, 100), QStringLiteral("t"));
        dlg.findChild<QSlider*>(QStringLiteral("lsParam"))->setValue(4);
        QCOMPARE(dlg.sliceCountForTest(), 4);

        QTemporaryDir out; QVERIFY(out.isValid());
        const QStringList files = dlg.exportTo(out.path());
        QCOMPARE(files.size(), 4);
        for (const QString& f : files) {
            QVERIFY(QFileInfo::exists(f));
            QVERIFY(f.endsWith(QStringLiteral(".png")));
            const QImage part(f);
            QCOMPARE(part.width(), 40);
            QCOMPARE(part.height(), 25);          // 100/4 等分
        }
        // 命名:t_1.png … t_4.png(4 片 → 补零宽度 1)。
        QVERIFY(QFileInfo::exists(QDir(out.path()).filePath(QStringLiteral("t_1.png"))));
        QVERIFY(QFileInfo::exists(QDir(out.path()).filePath(QStringLiteral("t_4.png"))));
    }

    void maxHeightExportRemainderLastSlice() {
        LongImageSplitDialog dlg(tallImage(40, 100), QStringLiteral("t"));
        dlg.findChild<QPushButton*>(QStringLiteral("lsStrategyHeight"))->click();     // 按高度上限
        dlg.findChild<QSlider*>(QStringLiteral("lsParam"))->setValue(30);
        QCOMPARE(dlg.sliceCountForTest(), 4);     // [30,30,30,10]

        QTemporaryDir out; QVERIFY(out.isValid());
        const QStringList files = dlg.exportTo(out.path());
        QCOMPARE(files.size(), 4);
        QCOMPARE(QImage(files.first()).height(), 30);
        QCOMPARE(QImage(files.last()).height(), 10);
        // 首片取自上半(红),末片取自下半(蓝)。
        QCOMPARE(QImage(files.first()).pixelColor(20, 15), QColor(Qt::red));
        QCOMPARE(QImage(files.last()).pixelColor(20, 5), QColor(Qt::blue));
    }

    void jpgFormatExportsJpg() {
        LongImageSplitDialog dlg(tallImage(40, 100), QStringLiteral("t"));
        dlg.findChild<QSlider*>(QStringLiteral("lsParam"))->setValue(2);
        dlg.findChild<QPushButton*>(QStringLiteral("lsFormatJpg"))->click();     // JPG
        QTemporaryDir out; QVERIFY(out.isValid());
        const QStringList files = dlg.exportTo(out.path());
        QCOMPARE(files.size(), 2);
        for (const QString& f : files) QVERIFY(f.endsWith(QStringLiteral(".jpg")));
    }

    void zeroPaddedNamingForManySlices() {
        LongImageSplitDialog dlg(tallImage(20, 120), QStringLiteral("t"));
        dlg.findChild<QSlider*>(QStringLiteral("lsParam"))->setValue(12);   // 12 片 → 补零宽度 2
        QCOMPARE(dlg.sliceCountForTest(), 12);
        QTemporaryDir out; QVERIFY(out.isValid());
        const QStringList files = dlg.exportTo(out.path());
        QCOMPARE(files.size(), 12);
        QVERIFY(QFileInfo::exists(QDir(out.path()).filePath(QStringLiteral("t_01.png"))));
        QVERIFY(QFileInfo::exists(QDir(out.path()).filePath(QStringLiteral("t_12.png"))));
    }

    void nullImageDisablesExport() {
        LongImageSplitDialog dlg(QImage(), QStringLiteral("t"));
        QCOMPARE(dlg.sliceCountForTest(), 0);
        QVERIFY(!dlg.findChild<QWidget*>(QStringLiteral("lsExport"))->isEnabled());
        QTemporaryDir out; QVERIFY(out.isValid());
        QVERIFY(dlg.exportTo(out.path()).isEmpty());
    }

    void emptyBaseNameFallsBack() {
        LongImageSplitDialog dlg(tallImage(20, 60), QString());   // 空主名 → 「长图」
        dlg.findChild<QSlider*>(QStringLiteral("lsParam"))->setValue(2);
        QTemporaryDir out; QVERIFY(out.isValid());
        const QStringList files = dlg.exportTo(out.path());
        QCOMPARE(files.size(), 2);
        QVERIFY(QFileInfo(files.first()).fileName().startsWith(QStringLiteral("长图_")));
    }

    // Codex 复核(中):浮点缩放 + 维度钳 ≥1,极端瘦高图不再被整数缩放算成 0 宽而消失。
    void previewFitClampsExtremeAspect() {
        const QRect t = SplitPreview::fittedTarget(QSize(3, 50000), QRect(0, 0, 400, 600));
        QVERIFY(t.width() >= 1);
        QVERIFY(t.height() >= 1);
        QVERIFY(t.height() <= 600);
        QVERIFY(SplitPreview::fittedTarget(QSize(), QRect(0, 0, 400, 600)).isEmpty());
        QVERIFY(SplitPreview::fittedTarget(QSize(100, 100), QRect()).isEmpty());
    }

    // Codex 复核(中):带 alpha 的切片导出 JPG 前合成白底,透明区不再被编码器当黑。
    void jpgFlattensAlphaToWhite() {
        QImage src(20, 40, QImage::Format_ARGB32);
        src.fill(Qt::transparent);                                 // 全透明
        LongImageSplitDialog dlg(src, QStringLiteral("t"));
        dlg.findChild<QSlider*>(QStringLiteral("lsParam"))->setValue(2);
        dlg.findChild<QPushButton*>(QStringLiteral("lsFormatJpg"))->click();   // JPG
        QTemporaryDir out; QVERIFY(out.isValid());
        const QStringList files = dlg.exportTo(out.path());
        QCOMPARE(files.size(), 2);
        const QImage r(files.first());
        QVERIFY(!r.isNull());
        QVERIFY(!r.hasAlphaChannel());                             // JPG 无 alpha
        const QColor c = r.pixelColor(10, 5);                      // 原透明处 → 白(JPG 有损,容差)
        QVERIFY2(c.red() > 240 && c.green() > 240 && c.blue() > 240, qPrintable(c.name()));
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(LongImageSplitDialog) {
    QApplication app(argc, argv);
    LongImageSplitDialogTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "LongImageSplitDialogTest.moc"
