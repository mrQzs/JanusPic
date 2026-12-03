// P21 MagnifierWidget：setParams 渲染补丁、聚焦源点出现在补丁中心、空图清空。
// in-process 直接编译（含 moc）。

#include "MagnifierWidget.h"

#include <QtTest>
#include <QImage>

class MagnifierWidgetTest : public QObject {
    Q_OBJECT
private slots:
    void setParamsRendersPatch();
    void focusPointAtPatchCenter();
    void nullSourceClearsPatch();
    void circleShapeKeepsCornersTransparent();
};

void MagnifierWidgetTest::setParamsRendersPatch() {
    MagnifierWidget w;
    w.resize(80, 80);
    QImage src(40, 40, QImage::Format_ARGB32);
    src.fill(QColor(30, 120, 200));
    w.setParams(src, QPoint(20, 20), 4.0, magnifier::Shape::Square);
    QCOMPARE(w.patch().size(), QSize(80, 80));
    QCOMPARE(w.patch().pixelColor(40, 40), QColor(30, 120, 200));
}

void MagnifierWidgetTest::focusPointAtPatchCenter() {
    MagnifierWidget w;
    w.resize(80, 80);
    QImage src(40, 40, QImage::Format_ARGB32);
    src.fill(Qt::white);
    src.setPixelColor(QPoint(12, 28), QColor(220, 30, 30));   // 偏心红点
    w.setParams(src, QPoint(12, 28), 4.0, magnifier::Shape::Square);
    // 聚焦该点 → 补丁中心应是红。
    QCOMPARE(w.patch().pixelColor(40, 40), QColor(220, 30, 30));
}

void MagnifierWidgetTest::nullSourceClearsPatch() {
    MagnifierWidget w;
    w.resize(80, 80);
    w.setParams(QImage(), QPoint(0, 0), 4.0, magnifier::Shape::Circle);
    QVERIFY(w.patch().isNull());
}

// 回归（Codex review P3）：圆形模式渲染后,角部应保持透明（不被矩形边框污染）。
void MagnifierWidgetTest::circleShapeKeepsCornersTransparent() {
    MagnifierWidget w;
    w.resize(80, 80);
    QImage src(40, 40, QImage::Format_ARGB32);
    src.fill(QColor(30, 120, 200));
    w.setParams(src, QPoint(20, 20), 4.0, magnifier::Shape::Circle);

    QImage shot(w.size(), QImage::Format_ARGB32);
    shot.fill(Qt::transparent);
    w.render(&shot);
    QCOMPARE(shot.pixelColor(0, 0).alpha(), 0);     // 左上角透明（圆外）
    QCOMPARE(shot.pixelColor(79, 79).alpha(), 0);   // 右下角透明
    QVERIFY(shot.pixelColor(40, 40).alpha() > 0);   // 中心不透明
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MagnifierWidget, MagnifierWidgetTest)
#include "MagnifierWidgetTest.moc"
