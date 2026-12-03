// 裁剪/旋转工作台视图：比例按钮 → 模型约束、角度盘 → 模型校正角、旋转换边、
// 画布命中测试、应用合成结果。仅驱动控件断言模型/结果，不做像素级截图。

#include "CropRotateDialog.h"
#include "CropRotateOperation.h"
#include "GeometryEngine.h"

#include <QButtonGroup>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QtTest>

using geometry::CropRotateDialog;
using geometry::CropCanvas;
using Grip = geometry::CropRotateModel::Grip;

namespace {
QImage makeProbe() {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(QColor(220, 30, 30));
    for (int y = 24; y < 48; ++y)
        for (int x = 0; x < 64; ++x)
            img.setPixelColor(x, y, QColor(30, 30, 220));
    return img;
}
}  // namespace

class CropRotateDialogTest : public QObject {
    Q_OBJECT
private slots:
    void operationParamsRoundTripAndRender();
    void ratioButtonLocksModelAndReadout();
    void angleSliderDrivesModel();
    void rotateSwapsOrientationAndCanvas();
    void canvasHitTestInsideAndOutside();
    void applyComposesResult();
    void applySaveAsComposesAndSetsFlag();
    void resetAllRestoresDefaults();

    // P11 底栏撤销/重做:旋转两次 → 撤销/重做/再撤销链。
    void undoRedoButtons() {
        QImage src(120, 90, QImage::Format_ARGB32);
        src.fill(Qt::darkGray);
        CropRotateDialog dlg(src);
        auto* undoBtn = dlg.findChild<QPushButton*>(QStringLiteral("cropUndo"));
        auto* redoBtn = dlg.findChild<QPushButton*>(QStringLiteral("cropRedo"));
        auto* rotR = dlg.findChild<QPushButton*>(QStringLiteral("cropRotR"));
        QVERIFY(undoBtn && redoBtn && rotR);
        QCOMPARE(dlg.model()->rot90(), 0);
        rotR->click();
        rotR->click();
        QCOMPARE(dlg.model()->rot90(), 180);
        undoBtn->click();
        QCOMPARE(dlg.model()->rot90(), 90);
        undoBtn->click();
        QCOMPARE(dlg.model()->rot90(), 0);
        redoBtn->click();
        QCOMPARE(dlg.model()->rot90(), 90);
        // 新操作清空重做。
        rotR->click();
        QCOMPARE(dlg.model()->rot90(), 180);
        redoBtn->click();
        QCOMPARE(dlg.model()->rot90(), 180);
    }

    // Codex review:键盘步进角度入撤销栈;undo 后滑杆同步;空白 press 不清 redo。
    void keyboardAngleUndoAndSliderSync() {
        QImage src(120, 90, QImage::Format_ARGB32);
        src.fill(Qt::darkGray);
        CropRotateDialog dlg(src);
        auto* angle = dlg.findChild<QSlider*>(QStringLiteral("cropAngle"));
        auto* undoBtn = dlg.findChild<QPushButton*>(QStringLiteral("cropUndo"));
        QVERIFY(angle && undoBtn);
        // 键盘步进(triggerAction 即 actionTriggered 路径)。
        angle->triggerAction(QAbstractSlider::SliderSingleStepAdd);
        QVERIFY(dlg.model()->angle() > 0.0);
        undoBtn->click();
        QCOMPARE(dlg.model()->angle(), 0.0);
        QCOMPARE(angle->value(), 0);   // restore 后滑杆同步

        // 角度重置钮入栈可撤销。
        angle->triggerAction(QAbstractSlider::SliderPageStepAdd);
        const double before = dlg.model()->angle();
        QVERIFY(before > 0.0);
        auto* reset = dlg.findChild<QPushButton*>(QStringLiteral("cropAngleReset"));
        QVERIFY(reset);
        reset->click();
        QCOMPARE(dlg.model()->angle(), 0.0);
        undoBtn->click();
        QCOMPARE(dlg.model()->angle(), before);

        // 比例撤销后按钮勾选同步(1:1 → 撤销 → 自由)。
        auto* r11 = dlg.findChild<QPushButton*>(QStringLiteral("cropRatio11"));
        auto* rFree = dlg.findChild<QPushButton*>(QStringLiteral("cropRatioFree"));
        QVERIFY(r11 && rFree);
        r11->click();
        QVERIFY(dlg.model()->ratioLocked());
        undoBtn->click();
        QVERIFY(!dlg.model()->ratioLocked());
        QVERIFY(rFree->isChecked());
        QVERIFY(!r11->isChecked());
    }

};

void CropRotateDialogTest::ratioButtonLocksModelAndReadout() {
    CropRotateDialog dlg(makeProbe());
    auto* oneToOne = dlg.findChild<QPushButton*>(QStringLiteral("cropRatio11"));
    QVERIFY(oneToOne);
    oneToOne->click();
    QVERIFY(dlg.model()->ratioLocked());
    auto* kvRatio = dlg.findChild<QLabel*>(QStringLiteral("cropKvRatio"));
    QVERIFY(kvRatio);
    QCOMPARE(kvRatio->text(), QStringLiteral("1 : 1"));
}

void CropRotateDialogTest::angleSliderDrivesModel() {
    CropRotateDialog dlg(makeProbe());
    auto* angle = dlg.findChild<QSlider*>(QStringLiteral("cropAngle"));
    QVERIFY(angle);
    angle->setValue(150);                       // ×10 → 15.0°
    QCOMPARE(dlg.model()->angle(), 15.0);
    auto* kvAngle = dlg.findChild<QLabel*>(QStringLiteral("cropKvAngle"));
    QVERIFY(kvAngle);
    QCOMPARE(kvAngle->text(), QStringLiteral("+15.0°"));
}

void CropRotateDialogTest::rotateSwapsOrientationAndCanvas() {
    CropRotateDialog dlg(makeProbe());
    dlg.resize(1040, 680);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    QCOMPARE(dlg.model()->orientedSize(), QSize(64, 48));
    QVERIFY(dlg.canvas()->displayRect().width() > dlg.canvas()->displayRect().height());

    dlg.findChild<QPushButton*>(QStringLiteral("cropRotR"))->click();
    QCOMPARE(dlg.model()->rot90(), 90);
    QCOMPARE(dlg.model()->orientedSize(), QSize(48, 64));
    QVERIFY(dlg.canvas()->displayRect().height() > dlg.canvas()->displayRect().width());
}

void CropRotateDialogTest::canvasHitTestInsideAndOutside() {
    CropRotateDialog dlg(makeProbe());
    dlg.resize(1040, 680);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    auto* cv = dlg.canvas();
    bool hit = false;
    cv->gripAt(cv->rect().center(), &hit);      // 画面中心落在裁剪框内
    QVERIFY(hit);
    cv->gripAt(QPoint(1, 1), &hit);             // 左上角在裁剪框外（边距区）
    QVERIFY(!hit);
}

void CropRotateDialogTest::applyComposesResult() {
    CropRotateDialog dlg(makeProbe());
    auto* apply = dlg.findChild<QPushButton*>(QStringLiteral("cropApply"));
    QVERIFY(apply);
    apply->click();
    QCOMPARE(dlg.result().isNull(), false);
    QCOMPARE(dlg.result().size(), dlg.model()->cropRect().size());
    QVERIFY(!dlg.saveAsRequested());   // 普通应用不请求另存为
}

void CropRotateDialogTest::applySaveAsComposesAndSetsFlag() {
    CropRotateDialog dlg(makeProbe());
    QVERIFY(!dlg.saveAsRequested());
    auto* btn = dlg.findChild<QPushButton*>(QStringLiteral("cropApplySaveAs"));
    QVERIFY(btn);
    btn->click();
    QVERIFY(dlg.saveAsRequested());              // B3:另存为意图置位
    QCOMPARE(dlg.result().isNull(), false);      // 且图已合成(先应用后另存)
    QCOMPARE(dlg.result().size(), dlg.model()->cropRect().size());
}

void CropRotateDialogTest::resetAllRestoresDefaults() {
    CropRotateDialog dlg(makeProbe());
    dlg.findChild<QPushButton*>(QStringLiteral("cropRatio11"))->click();
    dlg.findChild<QSlider*>(QStringLiteral("cropAngle"))->setValue(120);
    dlg.findChild<QPushButton*>(QStringLiteral("cropRotR"))->click();
    dlg.findChild<QPushButton*>(QStringLiteral("cropResetAll"))->click();
    QCOMPARE(dlg.model()->rot90(), 0);
    QCOMPARE(dlg.model()->angle(), 0.0);
    QVERIFY(!dlg.model()->ratioLocked());
}

// B7-T4:几何操作的参数往返、纯裁剪按像素精确、快捷旋转等同 rotateQuarter、明细文字、带参数打开工作台。
void CropRotateDialogTest::operationParamsRoundTripAndRender() {
    using geometry::CropRotateOperation;
    QImage img(200, 100, QImage::Format_ARGB32);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) img.setPixel(x, y, qRgb(x, y, (x + y) % 256));
    CropRotateOperation op;

    auto crop = CropRotateOperation::fullFrame();
    crop.box = QRectF(0.04, 0.1, 0.03, 0.5);              // 比工作台最小框还小:仍按选区精确裁
    const QVariantMap params = CropRotateOperation::toParams(crop, img.size());
    QVERIFY(CropRotateOperation::fromParams(params) == crop);
    const QImage cropped = op.apply(img, params, nullptr);
    QCOMPARE(cropped.size(), QSize(6, 50));
    QCOMPARE(cropped.pixel(0, 0), img.pixel(8, 10));
    QCOMPARE(op.titleFor(params), qtTrId("裁剪"));
    QCOMPARE(op.summarize(params), QStringLiteral("6 × 50 · 起点 (8, 10)"));

    auto turn = CropRotateOperation::fullFrame();
    turn.rot90 = 90;
    const QVariantMap turnParams = CropRotateOperation::toParams(turn, img.size());
    QCOMPARE(op.apply(img, turnParams, nullptr), geometry::rotateQuarter(img, 1));
    QCOMPARE(op.titleFor(turnParams), qtTrId("旋转"));

    auto straighten = CropRotateOperation::fullFrame();
    straighten.angle = 2.4;
    QCOMPARE(op.titleFor(CropRotateOperation::toParams(straighten, img.size())), qtTrId("旋转 / 拉直"));
    QVERIFY(op.summarize(CropRotateOperation::toParams(straighten, img.size())).contains(QStringLiteral("2.4")));

    // 「调整…」:工作台带着这一步的状态打开。
    CropRotateDialog dlg(img);
    auto state = CropRotateOperation::fullFrame();
    state.box = QRectF(0.2, 0.2, 0.5, 0.5);
    state.angle = -3.0;
    dlg.setInitialState(state);
    QVERIFY(dlg.model()->snapshot() == state);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(CropRotateDialog, CropRotateDialogTest)
#include "CropRotateDialogTest.moc"
