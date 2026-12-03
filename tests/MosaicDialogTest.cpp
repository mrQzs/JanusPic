// 马赛克工作台视图：风格按钮 → 模型、强度盘 → 模型+标签、画布框选新建/角标删除、
// 应用合成结果、清空。驱动控件/鼠标断言模型与结果。

#include "MosaicDialog.h"

#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"

#include <QApplication>
#include <QButtonGroup>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScopeGuard>
#include <QSlider>
#include <QListWidget>
#include <QtTest>

using mosaic::MosaicDialog;
using mosaic::MosaicCanvas;
using mosaic::Style;

namespace {
QImage makeRed() {
    QImage img(64, 48, QImage::Format_ARGB32);
    img.fill(QColor(220, 30, 30));
    return img;
}
void sendMouse(QWidget* w, QEvent::Type type, QPoint pos,
               Qt::MouseButton btn, Qt::MouseButtons btns) {
    QMouseEvent e(type, QPointF(pos), QPointF(pos), QPointF(w->mapToGlobal(pos)),
                  btn, btns, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}
}  // namespace

class MosaicDialogTest : public QObject {
    Q_OBJECT
private slots:
    void styleButtonSetsModelAndLabel();
    void strengthSliderDrivesModel();
    void drawingOnCanvasAddsRegion();
    void brushDragRecordsStrokeRegion();   // C3
    void clickingDeleteCornerRemovesRegion();
    void applyComposesResult();
    void clearRemovesAllRegions();
    void initialStrengthSyncsModelAndSlider();
    void themeSwitchRefreshesPanelWithoutRecursion();

    // 片10c:三态段选——非结果态画布只读(拖拽不建区),回结果态恢复交互。
    void viewModesGateCanvasInteraction() {
        MosaicDialog dlg(makeRed());
        dlg.resize(600, 400);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        // B4-04:对话框不再放 原图 / 对比 / 结果 切换,画布接口仍保留三态。
        MosaicCanvas* canvas = dlg.canvas();
        QCOMPARE(canvas->viewMode(), 2);   // 默认结果态
        canvas->setViewMode(0);            // 原图态:拖拽不建区
        const QRect dr = canvas->displayRect();
        sendMouse(canvas, QEvent::MouseButtonPress, dr.center() - QPoint(20, 15),
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(canvas, QEvent::MouseMove, dr.center() + QPoint(20, 15),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(canvas, QEvent::MouseButtonRelease, dr.center() + QPoint(20, 15),
                  Qt::LeftButton, Qt::NoButton);
        QCOMPARE(dlg.model()->count(), 0);

        canvas->setViewMode(2);         // 结果态:同样拖拽建区成功
        sendMouse(canvas, QEvent::MouseButtonPress, dr.center() - QPoint(20, 15),
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(canvas, QEvent::MouseMove, dr.center() + QPoint(20, 15),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(canvas, QEvent::MouseButtonRelease, dr.center() + QPoint(20, 15),
                  Qt::LeftButton, Qt::NoButton);
        QCOMPARE(dlg.model()->count(), 1);
    }

    // 片10c:区域撤销/重做——建区快照 → undo 回空 → redo 恢复;清空可撤销。
    void undoRedoRegions() {
        MosaicDialog dlg(makeRed());
        auto* undoBtn = dlg.findChild<QPushButton*>(QStringLiteral("mzUndo"));
        auto* redoBtn = dlg.findChild<QPushButton*>(QStringLiteral("mzRedo"));
        auto* clearBtn = dlg.findChild<QPushButton*>(QStringLiteral("mzClear"));
        QVERIFY(undoBtn && redoBtn && clearBtn);

        dlg.model()->addRegion(QRectF(0.1, 0.1, 0.3, 0.3));
        emit dlg.canvas()->regionsChanged();
        QTest::qWait(300);              // 越过防抖:快照 1(一个区域)
        QCOMPARE(dlg.model()->count(), 1);

        undoBtn->click();               // 回初始空态
        QCOMPARE(dlg.model()->count(), 0);
        redoBtn->click();               // 恢复区域
        QCOMPARE(dlg.model()->count(), 1);

        clearBtn->click();              // 清空(立即压栈)
        QCOMPARE(dlg.model()->count(), 0);
        undoBtn->click();               // 清空可撤销
        QCOMPARE(dlg.model()->count(), 1);
    }

    // 片5 B3 铺开:「应用并另存为…」置另存意图并走 applyAndAccept。
    void applySaveAsSetsFlagAndAccepts() {
        MosaicDialog dlg(makeRed());
        QVERIFY(!dlg.saveAsRequested());
        dlg.model()->addRegion(QRectF(0.1, 0.1, 0.3, 0.3));
        auto* btn = dlg.findChild<QPushButton*>(QStringLiteral("mzApplySaveAs"));
        QVERIFY(btn);
        btn->click();
        QVERIFY(dlg.saveAsRequested());
        QVERIFY(!dlg.result().isNull());                   // 已合成
        QCOMPARE(dlg.QDialog::result(), int(QDialog::Accepted));
    }

    // P15 回归:区域列表双击删除 → 模型移除+列表重编号+空态。
    void regionListDoubleClickRemoves() {
        QImage src(200, 150, QImage::Format_ARGB32);
        src.fill(Qt::gray);
        MosaicDialog dlg(src);
        const int a = dlg.model()->addRegion(QRectF(0.05, 0.05, 0.3, 0.3));
        const int b = dlg.model()->addRegion(QRectF(0.55, 0.55, 0.3, 0.3));
        QVERIFY(a > 0 && b > 0);
        emit dlg.canvas()->regionsChanged();   // 触发列表重建
        auto* list = dlg.findChild<QListWidget*>(QStringLiteral("mzRegionList"));
        QVERIFY(list);
        QCOMPARE(list->count(), 2);
        emit list->itemDoubleClicked(list->item(1));   // 删第二项(id=b)
        QCOMPARE(dlg.model()->count(), 1);
        QCOMPARE(dlg.model()->regions().first().id, a);
        QCOMPARE(list->count(), 1);
        QVERIFY(list->item(0)->text().startsWith(QStringLiteral("区域 1 ")));
        emit list->itemDoubleClicked(list->item(0));
        QCOMPARE(dlg.model()->count(), 0);
        // B4-04:空态是列表下的虚线占位卡,不再塞一条假行。
        QCOMPARE(list->count(), 0);
        auto* empty = dlg.findChild<QLabel*>(QStringLiteral("mzRegionEmpty"));
        QVERIFY(empty && !empty->isHidden());
        QVERIFY(empty->text().contains(QStringLiteral("还没有区域")));
    }
};

void MosaicDialogTest::styleButtonSetsModelAndLabel() {
    MosaicDialog dlg(makeRed());
    dlg.findChild<QPushButton*>(QStringLiteral("mzStyleBlur"))->click();
    QCOMPARE(dlg.model()->style(), Style::GaussianBlur);
    QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("mzStrengthLabel"))->text(),
             QStringLiteral("模糊半径"));
    dlg.findChild<QPushButton*>(QStringLiteral("mzStyleSolid"))->click();
    QCOMPARE(dlg.model()->style(), Style::SolidColor);
}

void MosaicDialogTest::strengthSliderDrivesModel() {
    MosaicDialog dlg(makeRed());
    auto* s = dlg.findChild<QSlider*>(QStringLiteral("mzStrength"));
    QVERIFY(s);
    s->setValue(30);
    QCOMPARE(dlg.model()->strength(), 30);
}

void MosaicDialogTest::drawingOnCanvasAddsRegion() {
    MosaicDialog dlg(makeRed());
    dlg.resize(1040, 680);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    auto* cv = dlg.canvas();
    const QRect dr = cv->displayRect();
    QVERIFY(!dr.isEmpty());
    const QPoint a = dr.topLeft() + QPoint(12, 12);
    const QPoint b = dr.center();
    sendMouse(cv, QEvent::MouseButtonPress,   a, Qt::LeftButton, Qt::LeftButton);
    sendMouse(cv, QEvent::MouseMove,          b, Qt::NoButton,   Qt::LeftButton);
    sendMouse(cv, QEvent::MouseButtonRelease, b, Qt::LeftButton, Qt::NoButton);
    QCOMPARE(dlg.model()->count(), 1);
}

// C3:切「画笔」后拖拽录制笔画区域,列表显示「画笔 · N 点」,
// 笔刷滑杆写模型。
void MosaicDialogTest::brushDragRecordsStrokeRegion() {
    MosaicDialog dlg(makeRed());
    dlg.resize(1040, 680);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));

    auto* brushBtn = dlg.findChild<QPushButton*>(QStringLiteral("mzShapeBrush"));
    QVERIFY(brushBtn);
    brushBtn->click();
    QCOMPARE(int(dlg.model()->drawShape()), int(mosaic::Shape::Brush));

    auto* slider = dlg.findChild<QSlider*>(QStringLiteral("mzBrushRadius"));
    QVERIFY(slider);
    slider->setValue(24);
    QCOMPARE(dlg.model()->brushRadiusPx(), 24);

    auto* cv = dlg.canvas();
    const QRect dr = cv->displayRect();
    QVERIFY(!dr.isEmpty());
    const QPoint a = dr.center() - QPoint(60, 0);
    const QPoint m1 = dr.center() - QPoint(20, 10);
    const QPoint m2 = dr.center() + QPoint(20, 10);
    const QPoint b = dr.center() + QPoint(60, 0);
    sendMouse(cv, QEvent::MouseButtonPress,   a,  Qt::LeftButton, Qt::LeftButton);
    sendMouse(cv, QEvent::MouseMove,          m1, Qt::NoButton,   Qt::LeftButton);
    sendMouse(cv, QEvent::MouseMove,          m2, Qt::NoButton,   Qt::LeftButton);
    sendMouse(cv, QEvent::MouseButtonRelease, b,  Qt::LeftButton, Qt::NoButton);

    QCOMPARE(dlg.model()->count(), 1);
    const auto& r = dlg.model()->regions().first();
    QCOMPARE(int(r.shape), int(mosaic::Shape::Brush));
    QVERIFY(r.strokeNorm.size() >= 3);   // 起点+途经+终点(抽稀后)
    QVERIFY(r.radiusNorm > 0.0);

    // 区域列表显示「画笔 · N 点」。
    auto* list = dlg.findChild<QListWidget*>(QStringLiteral("mzRegionList"));
    QVERIFY(list);
    QVERIFY(list->count() >= 1);
    QVERIFY(list->item(0)->text().contains(QStringLiteral("画笔")));
    QVERIFY(list->item(0)->text().contains(QStringLiteral("点")));
}

void MosaicDialogTest::clickingDeleteCornerRemovesRegion() {
    MosaicDialog dlg(makeRed());
    dlg.resize(1040, 680);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    const int id = dlg.model()->addRegion(QRectF(0.2, 0.2, 0.5, 0.5));
    QVERIFY(id > 0);
    auto* cv = dlg.canvas();
    const QRect rr = cv->regionRectInWidget(dlg.model()->regionAt(id)->box);
    const QPoint del(rr.right() - 8, rr.top() + 8);   // 右上角删除标
    bool onDel = false;
    QCOMPARE(cv->regionIdAt(del, &onDel), id);
    QVERIFY(onDel);
    sendMouse(cv, QEvent::MouseButtonPress, del, Qt::LeftButton, Qt::LeftButton);
    QCOMPARE(dlg.model()->count(), 0);
}

void MosaicDialogTest::applyComposesResult() {
    MosaicDialog dlg(makeRed());
    dlg.findChild<QPushButton*>(QStringLiteral("mzStyleSolid"))->click();
    dlg.model()->addRegion(QRectF(0.25, 0.25, 0.5, 0.5));
    dlg.findChild<QPushButton*>(QStringLiteral("mzApply"))->click();
    const QImage out = dlg.result();
    QVERIFY(!out.isNull());
    QCOMPARE(out.size(), QSize(64, 48));
    QCOMPARE(out.pixelColor(32, 24), QColor(0, 0, 0));        // 区域内变黑
    QCOMPARE(out.pixelColor(1, 1),   QColor(220, 30, 30));    // 区域外仍红
}

void MosaicDialogTest::clearRemovesAllRegions() {
    MosaicDialog dlg(makeRed());
    dlg.model()->addRegion(QRectF(0.1, 0.1, 0.3, 0.3));
    dlg.model()->addRegion(QRectF(0.5, 0.5, 0.3, 0.3));
    dlg.findChild<QPushButton*>(QStringLiteral("mzClear"))->click();
    QCOMPARE(dlg.model()->count(), 0);
    QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("mzCount"))->text(),
             QStringLiteral("0 个"));
    QVERIFY(!dlg.findChild<QLabel*>(QStringLiteral("mzRegionEmpty"))->isHidden());
}

// Codex review P2 回归：构造初始强度须同步到模型与滑块，避免显示与实际不符。
void MosaicDialogTest::initialStrengthSyncsModelAndSlider() {
    MosaicDialog dlg(makeRed(), 28);
    QCOMPARE(dlg.model()->strength(), 28);
    QCOMPARE(dlg.findChild<QSlider*>(QStringLiteral("mzStrength"))->value(), 28);
}

void MosaicDialogTest::themeSwitchRefreshesPanelWithoutRecursion() {
    const QPalette origPal = qApp->palette();
    const auto restorePal = qScopeGuard([&] { qApp->setPalette(origPal); });
    qApp->setPalette(janus::uikit::buildPalette(janus::plugin::ThemeMode::Light,
                                               janus::plugin::ThemeAccent::Viewer));

    MosaicDialog dlg(makeRed());
    dlg.resize(960, 640);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    auto* panel = dlg.findChild<QWidget*>(QStringLiteral("mzPanel"));
    QVERIFY(panel);
    const QString lightHair = janus::uikit::tokenColor(
        janus::plugin::ThemeToken::Hairline, janus::plugin::ThemeMode::Light).name();
    const QString darkHair = janus::uikit::tokenColor(
        janus::plugin::ThemeToken::Hairline, janus::plugin::ThemeMode::Dark).name();
    QVERIFY(panel->styleSheet().contains(lightHair));

    qApp->setPalette(janus::uikit::buildPalette(janus::plugin::ThemeMode::Dark,
                                               janus::plugin::ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QTRY_VERIFY(panel->styleSheet().contains(darkHair));

    qApp->setPalette(janus::uikit::buildPalette(janus::plugin::ThemeMode::Light,
                                               janus::plugin::ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QTRY_VERIFY(panel->styleSheet().contains(lightHair));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MosaicDialog, MosaicDialogTest)
#include "MosaicDialogTest.moc"
