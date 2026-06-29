// 标注工作台视图：工具/颜色/线宽/填充控件 → 画布，图层表随文档刷新、删除选中、
// 清除全部、应用扁平化。驱动控件断言画布状态与结果。

#include "AnnotationDialog.h"
#include "AnnotationCanvas.h"
#include "AnnotationDoc.h"

#include <QCheckBox>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QtTest>

using annotation::AnnotationDialog;
using annotation::Document;
using annotation::Item;
using annotation::Type;
using Tool = annotation::AnnotationCanvas::Tool;

namespace {
QImage makeWhite() {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(Qt::white);
    return img;
}
}  // namespace

class AnnotationDialogTest : public QObject {
    Q_OBJECT
private slots:
    void toolButtonSetsCanvasTool();
    void colorSwatchSetsCanvasColor();
    void widthAndFillDriveCanvas();
    void layerListReflectsDocument();
    void deleteSelectedViaButton();
    void clearAllEmptiesDocument();
    void applyFlattensResult();
};

void AnnotationDialogTest::toolButtonSetsCanvasTool() {
    AnnotationDialog dlg(makeWhite());
    dlg.findChild<QPushButton*>(QStringLiteral("anToolEllipse"))->click();
    QCOMPARE(dlg.canvas()->tool(), Tool::Ellipse);
    dlg.findChild<QPushButton*>(QStringLiteral("anToolText"))->click();
    QCOMPARE(dlg.canvas()->tool(), Tool::Text);
}

void AnnotationDialogTest::colorSwatchSetsCanvasColor() {
    AnnotationDialog dlg(makeWhite());
    dlg.findChild<QPushButton*>(QStringLiteral("anColorBlue"))->click();
    QCOMPARE(dlg.canvas()->color(), QColor(40, 120, 230));
}

void AnnotationDialogTest::widthAndFillDriveCanvas() {
    AnnotationDialog dlg(makeWhite());
    dlg.findChild<QSlider*>(QStringLiteral("anWidth"))->setValue(10);
    QCOMPARE(dlg.canvas()->lineWidth(), 10);
    dlg.findChild<QCheckBox*>(QStringLiteral("anFill"))->setChecked(true);
    QVERIFY(dlg.canvas()->filled());
}

void AnnotationDialogTest::layerListReflectsDocument() {
    AnnotationDialog dlg(makeWhite());
    dlg.canvas()->addText(QPoint(10, 10), QStringLiteral("hi"), 16);   // 经画布 → documentChanged
    auto* list = dlg.findChild<QListWidget*>(QStringLiteral("anLayerList"));
    QVERIFY(list);
    QCOMPARE(list->count(), 1);
    QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("anLayerCount"))->text(), QStringLiteral("1"));
}

void AnnotationDialogTest::deleteSelectedViaButton() {
    AnnotationDialog dlg(makeWhite());
    dlg.canvas()->addText(QPoint(10, 10), QStringLiteral("x"), 16);
    auto* list = dlg.findChild<QListWidget*>(QStringLiteral("anLayerList"));
    QCOMPARE(list->count(), 1);
    list->setCurrentRow(0);                              // 选中 → 画布 selectId
    QVERIFY(dlg.canvas()->selectedId() != -1);
    dlg.findChild<QPushButton*>(QStringLiteral("anDeleteSel"))->click();
    QCOMPARE(dlg.document()->count(), 0);
}

void AnnotationDialogTest::clearAllEmptiesDocument() {
    AnnotationDialog dlg(makeWhite());
    dlg.canvas()->addText(QPoint(10, 10), QStringLiteral("a"), 16);
    dlg.canvas()->addText(QPoint(20, 20), QStringLiteral("b"), 16);
    dlg.findChild<QPushButton*>(QStringLiteral("anClearAll"))->click();
    QCOMPARE(dlg.document()->count(), 0);
    QCOMPARE(dlg.findChild<QListWidget*>(QStringLiteral("anLayerList"))->count(), 0);
}

void AnnotationDialogTest::applyFlattensResult() {
    AnnotationDialog dlg(makeWhite());
    Item rect;
    rect.type = Type::Rect;
    rect.filled = true;
    rect.color = QColor(20, 20, 20);
    rect.points = {QPoint(10, 10), QPoint(50, 40)};
    dlg.document()->add(rect);
    dlg.findChild<QPushButton*>(QStringLiteral("anApply"))->click();
    const QImage out = dlg.result();
    QVERIFY(!out.isNull());
    QCOMPARE(out.size(), QSize(64, 48));
    QCOMPARE(out.pixelColor(30, 25), QColor(20, 20, 20));     // 填充矩形内
    QCOMPARE(out.pixelColor(2, 2),   QColor(Qt::white));      // 矩形外仍白
}

QTEST_MAIN(AnnotationDialogTest)
#include "AnnotationDialogTest.moc"
