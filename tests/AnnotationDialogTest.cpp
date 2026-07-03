// P21 标注工作台：浮条 11 工具与单键快捷键 → 画布，样式控件（颜色/描边/
// 不透明度/填充/端点/字号）联动新建默认与选中项，富图层表（眼睛显隐）、
// 撤销/重做、删除/清除、应用扁平化、导出带标注副本。

#include "AnnotationDialog.h"
#include "AnnotationCanvas.h"
#include "AnnotationDoc.h"

#include <QCheckBox>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

using annotation::AnnotationDialog;
using annotation::ArrowCap;
using annotation::Document;
using annotation::FillMode;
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
    void floatToolbarHasElevenToolsAndSwitches();
    void singleKeyShortcutsSwitchTools();
    void colorSwatchSetsCanvasColor();
    void widthOpacityFillCapDriveCanvas();
    void styleControlsMutateSelectedItem();
    void layerListShowsSubtitleAndEyeToggles();
    void undoRedoRoundTrip();
    void deleteSelectedViaButton();
    void clearAllEmptiesDocument();
    void applyFlattensResult();
    void exportCopyWritesFile();
    void defaultToolIsArrowAndHintFollows();
};

void AnnotationDialogTest::floatToolbarHasElevenToolsAndSwitches() {
    AnnotationDialog dlg(makeWhite());
    const QStringList names{
        QStringLiteral("anToolSelect"), QStringLiteral("anToolArrow"),
        QStringLiteral("anToolLine"), QStringLiteral("anToolRect"),
        QStringLiteral("anToolEllipse"), QStringLiteral("anToolFree"),
        QStringLiteral("anToolHighlight"), QStringLiteral("anToolText"),
        QStringLiteral("anToolCallout"), QStringLiteral("anToolNumber"),
        QStringLiteral("anToolBlur")};
    for (const QString& n : names) {
        auto* b = dlg.findChild<QToolButton*>(n);
        QVERIFY2(b, qPrintable(n));
        // C4b:11 工具全部换用库矢量图标(icons.js 设计名),不再字形占位。
        QVERIFY2(!b->icon().isNull(), qPrintable(n));
    }
    // 浮条容器存在且为画布子控件（贴画布左缘的浮层）。
    auto* tools = dlg.findChild<QWidget*>(QStringLiteral("anTools"));
    QVERIFY(tools);
    QCOMPARE(tools->parentWidget(), dlg.canvas());

    dlg.findChild<QToolButton*>(QStringLiteral("anToolEllipse"))->click();
    QCOMPARE(dlg.canvas()->tool(), Tool::Ellipse);
    dlg.findChild<QToolButton*>(QStringLiteral("anToolBlur"))->click();
    QCOMPARE(dlg.canvas()->tool(), Tool::Blur);
}

void AnnotationDialogTest::singleKeyShortcutsSwitchTools() {
    AnnotationDialog dlg(makeWhite());
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    QTest::keyClick(&dlg, Qt::Key_R);
    QCOMPARE(dlg.canvas()->tool(), Tool::Rect);
    QTest::keyClick(&dlg, Qt::Key_H);
    QCOMPARE(dlg.canvas()->tool(), Tool::Highlight);
    QTest::keyClick(&dlg, Qt::Key_N);
    QCOMPARE(dlg.canvas()->tool(), Tool::StepNumber);
    QTest::keyClick(&dlg, Qt::Key_V);
    QCOMPARE(dlg.canvas()->tool(), Tool::Select);
}

void AnnotationDialogTest::colorSwatchSetsCanvasColor() {
    AnnotationDialog dlg(makeWhite());
    // 设计 7 色板：品红替换旧黄；蓝为默认。
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("anColorMagenta")));
    dlg.findChild<QPushButton*>(QStringLiteral("anColorRed"))->click();
    QCOMPARE(dlg.canvas()->color(), QColor(0xe8, 0x48, 0x3c));
    QCOMPARE(dlg.canvas()->color(), QColor(0xe8, 0x48, 0x3c));
}

void AnnotationDialogTest::widthOpacityFillCapDriveCanvas() {
    AnnotationDialog dlg(makeWhite());
    dlg.findChild<QSlider*>(QStringLiteral("anWidth"))->setValue(10);
    QCOMPARE(dlg.canvas()->lineWidth(), 10);
    dlg.findChild<QSlider*>(QStringLiteral("anOpacity"))->setValue(40);
    QCOMPARE(dlg.canvas()->opacity(), 0.4);
    dlg.findChild<QPushButton*>(QStringLiteral("anFillSolid"))->click();
    QCOMPARE(dlg.canvas()->fillMode(), FillMode::Solid);
    dlg.findChild<QPushButton*>(QStringLiteral("anFillTranslucent"))->click();
    QCOMPARE(dlg.canvas()->fillMode(), FillMode::Translucent);
    dlg.findChild<QPushButton*>(QStringLiteral("anCapBoth"))->click();
    QCOMPARE(dlg.canvas()->arrowCap(), ArrowCap::Both);
    dlg.findChild<QSlider*>(QStringLiteral("anFontSize"))->setValue(30);
    QCOMPARE(dlg.canvas()->fontPointSize(), 30);
}

void AnnotationDialogTest::styleControlsMutateSelectedItem() {
    AnnotationDialog dlg(makeWhite());
    Item rect;
    rect.type = Type::Rect;
    rect.points = {QPoint(5, 5), QPoint(30, 30)};
    const int id = dlg.document()->add(rect);
    dlg.canvas()->selectId(id);
    // 设计 annotate.js 语义：样式控件作用于选中标注。
    dlg.findChild<QSlider*>(QStringLiteral("anWidth"))->setValue(9);
    QCOMPARE(dlg.document()->item(id)->lineWidth, 9);
    dlg.findChild<QPushButton*>(QStringLiteral("anColorOrange"))->click();
    QCOMPARE(dlg.document()->item(id)->color, QColor(0xf2, 0xa9, 0x3b));
    dlg.findChild<QPushButton*>(QStringLiteral("anFillSolid"))->click();
    QCOMPARE(dlg.document()->item(id)->fillMode, FillMode::Solid);

    // Blur 不消费颜色/描边/不透明度:样式操作不得改字段(no-op 不进撤销)。
    Item blur;
    blur.type = Type::Blur;
    blur.points = {QPoint(2, 2), QPoint(20, 20)};
    const int blurId = dlg.document()->add(blur);
    dlg.canvas()->selectId(blurId);
    const QColor before = dlg.document()->item(blurId)->color;
    dlg.findChild<QPushButton*>(QStringLiteral("anColorRed"))->click();
    QCOMPARE(dlg.document()->item(blurId)->color, before);
}

void AnnotationDialogTest::layerListShowsSubtitleAndEyeToggles() {
    AnnotationDialog dlg(makeWhite());
    dlg.canvas()->addText(QPoint(10, 10), QStringLiteral("你好"), 16);
    auto* list = dlg.findChild<QListWidget*>(QStringLiteral("anLayerList"));
    QVERIFY(list);
    QCOMPARE(list->count(), 1);
    const int id = dlg.document()->idsByZ().first();
    // 富行含眼睛钮；点击隐藏 → 文档 visible=false → flatten 不渲染。
    auto* eye = dlg.findChild<QToolButton*>(
        QStringLiteral("anLayerEye%1").arg(id));
    QVERIFY(eye);
    eye->click();
    QVERIFY(!dlg.document()->item(id)->visible);
    const QImage flat = dlg.document()->flatten(makeWhite());
    QCOMPARE(flat.pixelColor(12, 8), QColor(Qt::white));   // 隐藏后不渲染
}

void AnnotationDialogTest::undoRedoRoundTrip() {
    AnnotationDialog dlg(makeWhite());
    dlg.canvas()->addText(QPoint(10, 10), QStringLiteral("a"), 16);
    QCOMPARE(dlg.document()->count(), 1);
    dlg.findChild<QPushButton*>(QStringLiteral("anUndo"))->click();
    QCOMPARE(dlg.document()->count(), 0);
    dlg.findChild<QPushButton*>(QStringLiteral("anRedo"))->click();
    QCOMPARE(dlg.document()->count(), 1);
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
    rect.fillMode = FillMode::Solid;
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

void AnnotationDialogTest::exportCopyWritesFile() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    AnnotationDialog dlg(makeWhite());
    dlg.canvas()->addText(QPoint(10, 20), QStringLiteral("导出"), 14);
    const QString path = tmp.filePath(QStringLiteral("annotated.png"));
    QVERIFY(dlg.exportCopyTo(path));
    QCOMPARE(QImage(path).size(), QSize(64, 48));
}

void AnnotationDialogTest::defaultToolIsArrowAndHintFollows() {
    AnnotationDialog dlg(makeWhite());
    QCOMPARE(dlg.canvas()->tool(), Tool::Arrow);   // 设计默认工具
    auto* hint = dlg.findChild<QLabel*>(QStringLiteral("anHint"));
    QVERIFY(hint);
    QVERIFY(hint->text().contains(QStringLiteral("箭头")));
    dlg.findChild<QToolButton*>(QStringLiteral("anToolNumber"))->click();
    QVERIFY(hint->text().contains(QStringLiteral("自动递增")));

    // 离屏视觉核对:设 JANUS_SNAP_DIR 时存工作台帧(含浮条与提示条)。
    if (const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR"); !snapDir.isEmpty()) {
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        Item demo;
        demo.type = Type::StepNumber;
        demo.number = 1;
        demo.color = QColor(0xe8, 0x48, 0x3c);
        demo.points = {QPoint(20, 20)};
        dlg.document()->add(demo);
        dlg.canvas()->update();
        QTest::qWait(150);
        dlg.grab().save(QString::fromLocal8Bit(snapDir)
                        + QStringLiteral("/annotationdialog_offscreen.png"));
    }
}

QTEST_MAIN(AnnotationDialogTest)
#include "AnnotationDialogTest.moc"
