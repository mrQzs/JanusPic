// P21 标注工作台：浮条 11 工具与单键快捷键 → 画布，样式控件（颜色/描边/
// 不透明度/填充/端点/字号）联动新建默认与选中项，富图层表（眼睛显隐）、
// 撤销/重做、删除/清除、应用扁平化、导出带标注副本。

#include "AnnotationDialog.h"
#include "AnnotationCanvas.h"
#include "AnnotationDoc.h"

#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScopeGuard>
#include <QSlider>
#include <QTemporaryDir>
#include <QTimer>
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
    void copyComposesVisibleLayersAtSourceResolution();
    void copyFollowsUndoRedoWithoutChangingHistory();
    void textInputKeepsStandardCopyShortcut();
    void copyIsDisabledWithoutSource();
    void defaultToolIsArrowAndHintFollows();
    void blurModeAndStrengthDriveSelectedItem();
    void themeSwitchRefreshesChromeWithoutRecursion();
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

void AnnotationDialogTest::copyComposesVisibleLayersAtSourceResolution() {
    QImage source(64, 48, QImage::Format_ARGB32);
    source.fill(Qt::transparent);
    source.setPixelColor(1, 1, QColor(40, 80, 120, 80));
    const QImage original = source;
    AnnotationDialog dlg(source);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    Item visible;
    visible.type = Type::Rect;
    visible.fillMode = FillMode::Solid;
    visible.color = QColor(200, 30, 50, 128);
    visible.points = {QPoint(10, 10), QPoint(40, 35)};
    const int selected = dlg.document()->add(visible);
    Item hidden = visible;
    hidden.color = Qt::blue;
    hidden.visible = false;
    hidden.points = {QPoint(0, 0), QPoint(63, 47)};
    const int hiddenId = dlg.document()->add(hidden);
    dlg.canvas()->documentChanged();
    dlg.canvas()->selectId(selected);
    const auto ids = dlg.document()->idsByZ();
    QSignalSpy accepted(&dlg, &QDialog::accepted);
    QSignalSpy rejected(&dlg, &QDialog::rejected);
    auto* copy = dlg.findChild<QPushButton*>(QStringLiteral("anCopyImage"));
    QVERIFY(copy);
    QApplication::clipboard()->clear();
    copy->click();

    const QImage copied = QApplication::clipboard()->image();
    QCOMPARE(copied.size(), source.size());
    const QColor composited = copied.pixelColor(20, 20);
    QCOMPARE(composited.alpha(), 128);
    // Raster compositing may round an 8-bit premultiplied color by one level.
    QVERIFY(qAbs(composited.red() - visible.color.red()) <= 1);
    QVERIFY(qAbs(composited.green() - visible.color.green()) <= 1);
    QVERIFY(qAbs(composited.blue() - visible.color.blue()) <= 1);
    QCOMPARE(copied.pixelColor(1, 1), source.pixelColor(1, 1));
    QCOMPARE(copied.pixelColor(60, 40).alpha(), 0);
    QCOMPARE(source, original);
    QCOMPARE(dlg.document()->idsByZ(), ids);
    QCOMPARE(dlg.canvas()->selectedId(), selected);
    QVERIFY(!dlg.document()->item(hiddenId)->visible);
    QVERIFY(dlg.result().isNull());
    QVERIFY(dlg.isVisible());
    QCOMPARE(accepted.count(), 0);
    QCOMPARE(rejected.count(), 0);
    // B4-03:复制反馈是画布顶部的轻提示(底栏不再放说明文字)。
    auto* toast = dlg.findChild<QLabel*>(QStringLiteral("anCopiedToast"));
    QVERIFY(toast && !toast->isHidden());
    QVERIFY(toast->text().contains(QStringLiteral("已复制")));
}

void AnnotationDialogTest::copyFollowsUndoRedoWithoutChangingHistory() {
    const QImage source = makeWhite();
    AnnotationDialog dlg(source);
    Item rect;
    rect.type = Type::Rect;
    rect.fillMode = FillMode::Solid;
    rect.color = Qt::red;
    rect.points = {QPoint(10, 10), QPoint(40, 35)};
    dlg.document()->add(rect);
    dlg.canvas()->documentChanged();
    auto* copy = dlg.findChild<QPushButton*>(QStringLiteral("anCopyImage"));
    QVERIFY(copy);
    copy->click();
    const QImage annotated = QApplication::clipboard()->image();
    QCOMPARE(annotated.pixelColor(20, 20), QColor(Qt::red));
    dlg.findChild<QPushButton*>(QStringLiteral("anUndo"))->click();
    QCOMPARE(dlg.document()->count(), 0);
    copy->click();
    QCOMPARE(QApplication::clipboard()->image(), source);
    // Copy after undo must not truncate redo or introduce an undo entry.
    dlg.findChild<QPushButton*>(QStringLiteral("anRedo"))->click();
    QCOMPARE(dlg.document()->count(), 1);
    copy->click();
    QCOMPARE(QApplication::clipboard()->image(), annotated);
    dlg.findChild<QPushButton*>(QStringLiteral("anUndo"))->click();
    QCOMPARE(dlg.document()->count(), 0);
    QVERIFY(dlg.result().isNull());
}

void AnnotationDialogTest::textInputKeepsStandardCopyShortcut() {
    AnnotationDialog dlg(makeWhite());
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    QApplication::clipboard()->clear();
    bool exercised = false;
    QTimer editInput;
    editInput.setInterval(10);
    connect(&editInput, &QTimer::timeout, &dlg, [&] {
        auto* input = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        if (!input) return;
        editInput.stop();
        auto* field = input->findChild<QLineEdit*>();
        if (field) {
            field->setText(QStringLiteral("copy annotation text"));
            field->setFocus();
            field->selectAll();
            QTest::keyClick(field, Qt::Key_C, Qt::ControlModifier);
            exercised = true;
        }
        input->accept();
    });
    // Bound the nested modal loop even if locating the input fails.
    QTimer deadline;
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, &dlg, [&] {
        if (auto* input = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
            input->reject();
    });
    editInput.start();
    deadline.start(2000);
    dlg.canvas()->textRequested(QPoint(10, 20));
    editInput.stop();
    deadline.stop();
    QVERIFY(exercised);
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("copy annotation text"));
    QVERIFY(QApplication::clipboard()->image().isNull());
    QCOMPARE(dlg.document()->count(), 1);
    QCOMPARE(dlg.document()->item(dlg.document()->idsByZ().first())->text,
             QStringLiteral("copy annotation text"));
}

void AnnotationDialogTest::copyIsDisabledWithoutSource() {
    AnnotationDialog dlg{QImage()};
    auto* copy = dlg.findChild<QPushButton*>(QStringLiteral("anCopyImage"));
    QVERIFY(copy);
    QVERIFY(!copy->isEnabled());
    QApplication::clipboard()->setText(QStringLiteral("existing clipboard"));
    copy->click();
    QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("existing clipboard"));
}

void AnnotationDialogTest::blurModeAndStrengthDriveSelectedItem() {
    // B4-03:遮挡/模糊只出「方式 / 强度」和一句说明;遮挡是实块,收起强度。
    AnnotationDialog dlg(makeWhite());
    dlg.show();
    dlg.findChild<QToolButton*>(QStringLiteral("anToolBlur"))->click();
    auto* strength = dlg.findChild<QSlider*>(QStringLiteral("anBlurStrength"));
    auto* cover = dlg.findChild<QPushButton*>(QStringLiteral("anBlurModeCover"));
    QVERIFY(strength && cover);
    QVERIFY(strength->isVisible());
    QVERIFY(dlg.findChild<QLabel*>(QStringLiteral("anBlurNote"))->isVisible());
    QVERIFY(!dlg.findChild<QPushButton*>(QStringLiteral("anColorRed"))->isVisible());

    Item blur;
    blur.type = Type::Blur;
    blur.points = {QPoint(2, 2), QPoint(30, 30)};
    const int id = dlg.document()->add(blur);
    dlg.canvas()->setTool(Tool::Select);
    dlg.canvas()->selectId(id);
    strength->setValue(20);
    QCOMPARE(dlg.document()->item(id)->blurStrength, 20);
    cover->click();
    QCOMPARE(dlg.document()->item(id)->blurMode, annotation::BlurMode::Cover);
    QVERIFY(cover->isChecked());
    QVERIFY(!strength->isVisible());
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

void AnnotationDialogTest::themeSwitchRefreshesChromeWithoutRecursion() {
    const QPalette origPal = qApp->palette();
    const auto restorePal = qScopeGuard([&] { qApp->setPalette(origPal); });
    qApp->setPalette(janus::uikit::buildPalette(janus::plugin::ThemeMode::Light,
                                               janus::plugin::ThemeAccent::Viewer));

    AnnotationDialog dlg(makeWhite());
    dlg.resize(960, 640);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    auto* tools = dlg.findChild<QWidget*>(QStringLiteral("anTools"));
    QVERIFY(tools);
    const QString lightRaised = janus::uikit::tokenColor(
        janus::plugin::ThemeToken::SurfaceRaised, janus::plugin::ThemeMode::Light).name();
    const QString darkRaised = janus::uikit::tokenColor(
        janus::plugin::ThemeToken::SurfaceRaised, janus::plugin::ThemeMode::Dark).name();
    QVERIFY(tools->styleSheet().contains(lightRaised));

    qApp->setPalette(janus::uikit::buildPalette(janus::plugin::ThemeMode::Dark,
                                               janus::plugin::ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QTRY_VERIFY(tools->styleSheet().contains(darkRaised));

    qApp->setPalette(janus::uikit::buildPalette(janus::plugin::ThemeMode::Light,
                                               janus::plugin::ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QTRY_VERIFY(tools->styleSheet().contains(lightRaised));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(AnnotationDialog, AnnotationDialogTest)
#include "AnnotationDialogTest.moc"
