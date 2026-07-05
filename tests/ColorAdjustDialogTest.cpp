// 片10a 调色对话框:三态对比段选(原图/对比/结果)与参数快照撤销/重做
// (debounce 超时记快照,undo/redo 在栈间搬移,setParams 全字段覆盖)。

#include "ColorAdjustDialog.h"
#include "ColorAdjustEngine.h"

#include <QtTest>
#include <QLabel>
#include <QPushButton>
#include <QSlider>

namespace {
QImage makeBase() {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(QColor(110, 120, 130));
    return img;
}
ColorAdjustDialog* makeDialog() {
    return new ColorAdjustDialog(
        makeBase(),
        [](const QString&, const QString&) {},          // save 桩
        []() { return QStringList{}; },                 // list 桩
        [](const QString&) { return QString(); });      // read 桩
}
}  // namespace

class ColorAdjustDialogTest : public QObject {
    Q_OBJECT
private slots:
    // 三态段选互斥;原图态与结果态(参数非恒等)预览像素不同。
    void viewSegmentsToggleAndDiffer() {
        auto* dlg = makeDialog();
        auto* before = dlg->findChild<QPushButton*>(QStringLiteral("caViewBefore"));
        auto* compare = dlg->findChild<QPushButton*>(QStringLiteral("caViewCompare"));
        auto* after = dlg->findChild<QPushButton*>(QStringLiteral("caViewAfter"));
        auto* preview = dlg->findChild<QLabel*>(QStringLiteral("caPreview"));
        QVERIFY(before && compare && after && preview);
        QVERIFY(after->isChecked());   // 默认结果态

        dlg->findChild<QSlider*>(QStringLiteral("caBrightness"))->setValue(80);
        QTRY_VERIFY_WITH_TIMEOUT(!preview->pixmap().isNull(), 3000);
        QTest::qWait(250);             // 越过 debounce,结果态已渲染提亮图
        const QImage resultShot = preview->pixmap().toImage();

        before->click();               // 切原图
        QVERIFY(before->isChecked());
        QVERIFY(!after->isChecked());
        const QImage baseShot = preview->pixmap().toImage();
        QVERIFY(baseShot != resultShot);   // 提亮 80 与原图像素必不同

        compare->click();              // 对比态可切且渲染不崩
        QVERIFY(compare->isChecked());
        QVERIFY(!preview->pixmap().isNull());
        delete dlg;
    }

    // 撤销/重做:改参数 → 快照 → undo 回恒等 → redo 恢复。
    void undoRedoRoundTrip() {
        auto* dlg = makeDialog();
        auto* slider = dlg->findChild<QSlider*>(QStringLiteral("caBrightness"));
        auto* undoBtn = dlg->findChild<QPushButton*>(QStringLiteral("caUndo"));
        auto* redoBtn = dlg->findChild<QPushButton*>(QStringLiteral("caRedo"));
        QVERIFY(slider && undoBtn && redoBtn);
        QVERIFY(dlg->params().isIdentity());

        slider->setValue(60);
        QTest::qWait(300);             // debounce 超时:记快照
        QCOMPARE(dlg->params().brightness, 60);

        undoBtn->click();              // 回初始恒等
        QVERIFY(dlg->params().isIdentity());
        QCOMPARE(slider->value(), 0);

        redoBtn->click();              // 重做恢复
        QCOMPARE(dlg->params().brightness, 60);
        QCOMPARE(slider->value(), 60);

        undoBtn->click();
        undoBtn->click();              // 到底:再撤无害
        QVERIFY(dlg->params().isIdentity());
        delete dlg;
    }
};

QTEST_MAIN(ColorAdjustDialogTest)
#include "ColorAdjustDialogTest.moc"
