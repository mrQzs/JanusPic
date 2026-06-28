// 裁剪/旋转工作台视图：比例按钮 → 模型约束、角度盘 → 模型校正角、旋转换边、
// 画布命中测试、应用合成结果。仅驱动控件断言模型/结果，不做像素级截图。

#include "CropRotateDialog.h"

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
    void ratioButtonLocksModelAndReadout();
    void angleSliderDrivesModel();
    void rotateSwapsOrientationAndCanvas();
    void canvasHitTestInsideAndOutside();
    void applyComposesResult();
    void resetAllRestoresDefaults();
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

QTEST_MAIN(CropRotateDialogTest)
#include "CropRotateDialogTest.moc"
