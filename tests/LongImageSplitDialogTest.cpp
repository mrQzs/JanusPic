// 片H2(F09/P26) 长图分割对话框:策略/参数→切片数、QuickSaver 批量导出(数量/尺寸/命名/格式)。
// 直接编译对话框 + 引擎源(插件私有),链 janus-core 取 QuickSaver。offscreen。

#include "LongImageSplitDialog.h"
#include "SliceEngine.h"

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
        QCOMPARE(dlg.findChild<QComboBox*>(QStringLiteral("lsStrategy"))->currentData().toInt(), 0);
        QCOMPARE(dlg.findChild<QSpinBox*>(QStringLiteral("lsParam"))->value(), 3);
        QCOMPARE(dlg.sliceCountForTest(), 3);
    }

    void equalExportWritesAllSlices() {
        LongImageSplitDialog dlg(tallImage(40, 100), QStringLiteral("t"));
        dlg.findChild<QSpinBox*>(QStringLiteral("lsParam"))->setValue(4);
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
        dlg.findChild<QComboBox*>(QStringLiteral("lsStrategy"))->setCurrentIndex(1);   // 按高度上限
        dlg.findChild<QSpinBox*>(QStringLiteral("lsParam"))->setValue(30);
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
        dlg.findChild<QSpinBox*>(QStringLiteral("lsParam"))->setValue(2);
        dlg.findChild<QComboBox*>(QStringLiteral("lsFormat"))->setCurrentIndex(1);     // JPG
        QTemporaryDir out; QVERIFY(out.isValid());
        const QStringList files = dlg.exportTo(out.path());
        QCOMPARE(files.size(), 2);
        for (const QString& f : files) QVERIFY(f.endsWith(QStringLiteral(".jpg")));
    }

    void zeroPaddedNamingForManySlices() {
        LongImageSplitDialog dlg(tallImage(20, 120), QStringLiteral("t"));
        dlg.findChild<QSpinBox*>(QStringLiteral("lsParam"))->setValue(12);   // 12 片 → 补零宽度 2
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
        dlg.findChild<QSpinBox*>(QStringLiteral("lsParam"))->setValue(2);
        QTemporaryDir out; QVERIFY(out.isValid());
        const QStringList files = dlg.exportTo(out.path());
        QCOMPARE(files.size(), 2);
        QVERIFY(QFileInfo(files.first()).fileName().startsWith(QStringLiteral("长图_")));
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    LongImageSplitDialogTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "LongImageSplitDialogTest.moc"
