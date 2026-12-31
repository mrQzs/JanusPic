// 片10a 调色对话框:三态对比段选(原图/对比/结果)与参数快照撤销/重做
// (debounce 超时记快照,undo/redo 在栈间搬移,setParams 全字段覆盖)。

#include "ColorAdjustDialog.h"
#include "ColorAdjustEngine.h"
#include "ColorAdjustOperation.h"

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
    void operationParamsRoundTripIncludingCurvesAndHsl();
    // 三态段选互斥;原图态与结果态(参数非恒等)预览像素不同。
    void viewSegmentsToggleAndDiffer() {
        auto* dlg = makeDialog();
        auto* before = dlg->findChild<QPushButton*>(QStringLiteral("caViewBefore"));
        auto* compare = dlg->findChild<QPushButton*>(QStringLiteral("caViewCompare"));
        auto* after = dlg->findChild<QPushButton*>(QStringLiteral("caViewAfter"));
        auto* preview = dlg->findChild<QLabel*>(QStringLiteral("caPreview"));
        QVERIFY(before && compare && after && preview);
        QVERIFY(after->isChecked());   // 默认结果态

        QTRY_VERIFY_WITH_TIMEOUT(!preview->pixmap().isNull(), 3000);
        const QImage initialShot = preview->pixmap().toImage();
        dlg->findChild<QSlider*>(QStringLiteral("caBrightness"))->setValue(80);
        QTRY_VERIFY_WITH_TIMEOUT(preview->pixmap().toImage() != initialShot, 5000);
        const QImage resultShot = preview->pixmap().toImage();

        before->click();               // 切原图
        QVERIFY(before->isChecked());
        QVERIFY(!after->isChecked());
        QTRY_VERIFY_WITH_TIMEOUT(preview->pixmap().toImage() != resultShot, 3000);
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

    void dialogSupportsMaximizeAndScalesHighResPreviewWithoutUpscalingSmallImages() {
        // 1. High-resolution image: Maximize button enabled + preview grows dynamically with window resize.
        QImage hiRes(2400, 1600, QImage::Format_ARGB32);
        hiRes.fill(QColor(80, 130, 200));
        auto* dlg = new ColorAdjustDialog(hiRes, {}, {}, {});
        const auto cleanupHi = qScopeGuard([&] { delete dlg; });
        QVERIFY(dlg->windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
        QVERIFY(dlg->isSizeGripEnabled());

        dlg->resize(1000, 640);
        dlg->show();
        QVERIFY(QTest::qWaitForWindowExposed(dlg));
        auto* preview = dlg->findChild<QLabel*>(QStringLiteral("caPreview"));
        QVERIFY(preview);
        QTRY_VERIFY_WITH_TIMEOUT(!preview->pixmap().isNull(), 3000);
        const QSize smallStagePixmap = preview->pixmap().deviceIndependentSize().toSize();
        QVERIFY(smallStagePixmap.width() > 240);

        dlg->resize(1680, 1020);
        QCoreApplication::processEvents();
        QTRY_VERIFY_WITH_TIMEOUT(
            preview->pixmap().deviceIndependentSize().width() > smallStagePixmap.width() + 200,
            2000);

        // 2. Boundary / negative guard: small 180x120 image must NOT be upscaled blurry past 100%.
        QImage tiny(180, 120, QImage::Format_ARGB32);
        tiny.fill(QColor(180, 90, 60));
        ColorAdjustDialog tinyDlg(tiny, {}, {}, {});
        tinyDlg.resize(1400, 900);
        tinyDlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&tinyDlg));
        auto* tinyPreview = tinyDlg.findChild<QLabel*>(QStringLiteral("caPreview"));
        QVERIFY(tinyPreview);
        QTRY_VERIFY_WITH_TIMEOUT(!tinyPreview->pixmap().isNull(), 3000);
        QCOMPARE(tinyPreview->pixmap().deviceIndependentSize().toSize(), QSize(180, 120));
    }
};

// B7-T4:调色参数全部字段(含曲线与 HSL)往返后渲染逐位一致;明细只列改过的项。
void ColorAdjustDialogTest::operationParamsRoundTripIncludingCurvesAndHsl() {
    using color_adjust::ColorAdjustOperation;
    color_adjust::Params p;
    p.brightness = 35;
    p.contrast = 1.18;
    p.temperature = 12;
    p.curveRgb = {QPointF(0, 0), QPointF(0.5, 0.6), QPointF(1, 1)};
    p.hsl[2] = {10, -20, 5};
    const QVariantMap params = ColorAdjustOperation::toParams(p);
    const color_adjust::Params back = ColorAdjustOperation::fromParams(params);
    QCOMPARE(back.brightness, 35);
    QCOMPARE(back.curveRgb, p.curveRgb);
    QCOMPARE(back.hsl[2].saturation, -20);
    QImage img(32, 16, QImage::Format_ARGB32);
    for (int x = 0; x < 32; ++x)
        for (int y = 0; y < 16; ++y) img.setPixel(x, y, qRgb(x * 8, y * 16, 128));
    ColorAdjustOperation op;
    QCOMPARE(op.apply(img, params, nullptr), color_adjust::apply(img, p));
    const QString detail = op.summarize(params);
    QVERIFY(detail.contains(qtTrId("亮度") + QStringLiteral(" +35")));
    QVERIFY(detail.contains(qtTrId("对比度") + QStringLiteral(" +18")));
    QVERIFY(detail.contains(qtTrId("色温") + QStringLiteral(" +12")));
    QVERIFY(!detail.contains(qtTrId("锐化")));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ColorAdjustDialog, ColorAdjustDialogTest)
#include "ColorAdjustDialogTest.moc"
