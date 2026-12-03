#include "PrintLayout.h"

#include <QtTest/QtTest>

using janus::ui::computePrintTarget;

namespace {
// 整数化比较，容许浮点末位误差。
void cmpRect(const QRectF& got, const QRectF& want) {
    QCOMPARE(qRound(got.x()),      qRound(want.x()));
    QCOMPARE(qRound(got.y()),      qRound(want.y()));
    QCOMPARE(qRound(got.width()),  qRound(want.width()));
    QCOMPARE(qRound(got.height()), qRound(want.height()));
}
}

class PrintLayoutTest : public QObject {
    Q_OBJECT
private slots:
    void landscapeFitsWidthCentered() {
        const QRectF t = computePrintTarget(QSizeF(4000, 2000), QRectF(0, 0, 800, 1000));
        cmpRect(t, QRectF(0, 300, 800, 400));   // 宽受限，竖向居中
    }
    void portraitFitsHeightCentered() {
        const QRectF t = computePrintTarget(QSizeF(2000, 4000), QRectF(0, 0, 800, 1000));
        cmpRect(t, QRectF(150, 0, 500, 1000));  // 高受限，横向居中
    }
    void squareCentered() {
        const QRectF t = computePrintTarget(QSizeF(1000, 1000), QRectF(0, 0, 800, 1000));
        cmpRect(t, QRectF(0, 100, 800, 800));
    }
    void offsetPageContainsAndCenters() {
        const QRectF page(40, 40, 720, 920);
        const QRectF t = computePrintTarget(QSizeF(1000, 1000), page);
        QVERIFY(page.contains(t));                                   // 完全落在可打印区内
        QCOMPARE(qRound(t.center().x()), qRound(page.center().x())); // 居中
        QCOMPARE(qRound(t.center().y()), qRound(page.center().y()));
    }
    void emptyInputsReturnEmpty() {
        QVERIFY(computePrintTarget(QSizeF(), QRectF(0, 0, 800, 1000)).isEmpty());
        QVERIFY(computePrintTarget(QSizeF(100, 100), QRectF()).isEmpty());
    }

    // ---- P23 多版 / 联系表版式几何 ----
    void nupGridMatchesDesignTable() {
        using janus::ui::print_layout::nupGrid;
        // 设计稿 NUP_GRID(纵向纸,rows×cols):2→[1,2] 4→[2,2] 6→[2,3]
        // 9→[3,3] 16→[4,4]。
        QCOMPARE(nupGrid(2, false),  QSize(2, 1));   // QSize(w=cols,h=rows)
        QCOMPARE(nupGrid(4, false),  QSize(2, 2));
        QCOMPARE(nupGrid(6, false),  QSize(3, 2));
        QCOMPARE(nupGrid(9, false),  QSize(3, 3));
        QCOMPARE(nupGrid(16, false), QSize(4, 4));
        // 横向纸行列互换。
        QCOMPARE(nupGrid(2, true), QSize(1, 2));
        QCOMPARE(nupGrid(6, true), QSize(2, 3));
        // 非法值回退 2×2。
        QCOMPARE(nupGrid(5, false), QSize(2, 2));
    }
    void contactSheetRowsFromPrintableArea() {
        using janus::ui::print_layout::contactSheetRows;
        // A4 纵向默认边距:可打印 186×273mm,5 列 gap3:
        // 单元宽=(186-4×3)/5=34.8,高=34.8/1.5=23.2,行=floor((273+3)/26.2)=10。
        QCOMPARE(contactSheetRows(273.0, 186.0, 5, 3.0), 10);
        // 至少 1 行。
        QCOMPARE(contactSheetRows(10.0, 186.0, 5, 3.0), 1);
        // 非法输入回退 1。
        QCOMPARE(contactSheetRows(273.0, 186.0, 0, 3.0), 1);
    }
    void cellRectsPartitionWithoutOverlap() {
        using janus::ui::print_layout::cellRects;
        const auto cells = cellRects(QRectF(10, 10, 100, 200), 2, 2, 10.0);
        QCOMPARE(cells.size(), 4);
        // 2×2 + gap10:单元 45×95。
        QCOMPARE(qRound(cells[0].width()), 45);
        QCOMPARE(qRound(cells[0].height()), 95);
        // 行主序:第 2 个在右侧,第 3 个在下一行。
        QVERIFY(cells[1].left() > cells[0].right());
        QVERIFY(cells[2].top() > cells[0].bottom());
        // 全部落在区域内。
        for (const QRectF& c : cells)
            QVERIFY(QRectF(10, 10, 100, 200).contains(c));
    }
    void pageCountCeils() {
        using janus::ui::print_layout::pageCount;
        QCOMPARE(pageCount(24, 1), 24);
        QCOMPARE(pageCount(24, 4), 6);
        QCOMPARE(pageCount(25, 4), 7);
        QCOMPARE(pageCount(0, 4), 0);
        QCOMPARE(pageCount(24, 0), 0);
    }
    void placeInCellModes() {
        using janus::ui::print_layout::placeInCell;
        using janus::ui::print_layout::ScaleMode;
        const QRectF cell(0, 0, 100, 100);
        bool rotated = false;
        // Fit:横图 2:1 → 100×50 居中。
        const QRectF fit = placeInCell(cell, QSize(2000, 1000), ScaleMode::Fit,
                                       300.0, 100.0, true, false, &rotated);
        QCOMPARE(qRound(fit.width()), 100);
        QCOMPARE(qRound(fit.height()), 50);
        QCOMPARE(qRound(fit.top()), 25);
        QVERIFY(!rotated);
        // Fill:按扩展铺满(可溢出,调用方剪裁)。
        const QRectF fill = placeInCell(cell, QSize(2000, 1000), ScaleMode::Fill,
                                        300.0, 100.0, true, false, &rotated);
        QVERIFY(fill.width() >= 199.0);
        QCOMPARE(qRound(fill.height()), 100);
        // Actual:300dpi 下 2000px = 2000/300 英寸 = 169.3mm。
        const QRectF act = placeInCell(cell, QSize(2000, 1000), ScaleMode::Actual,
                                       300.0, 100.0, true, false, &rotated);
        QCOMPARE(qRound(act.width()), 169);
        // Custom 50%:Fit 尺寸的一半。
        const QRectF half = placeInCell(cell, QSize(2000, 1000), ScaleMode::Custom,
                                        300.0, 50.0, true, false, &rotated);
        QCOMPARE(qRound(half.width()), 50);
        // 不旋转:竖图 1:2 进宽扁格 100×50 → 高受限 25×50。
        const QRectF noRot = placeInCell(QRectF(0, 0, 100, 50), QSize(1000, 2000),
                                         ScaleMode::Fit, 300.0, 100.0, true,
                                         false, &rotated);
        QVERIFY(!rotated);
        QCOMPARE(qRound(noRot.width()), 25);
        // rotateToFit:旋转后显示宽高互换(2:1)恰满 100×50;返回旋转后
        // 外接目标矩形,rotated=true 让渲染方旋转绘制。
        const QRectF rot = placeInCell(QRectF(0, 0, 100, 50), QSize(1000, 2000),
                                       ScaleMode::Fit, 300.0, 100.0, true,
                                       true, &rotated);
        QVERIFY(rotated);
        QCOMPARE(qRound(rot.width()), 100);
        QCOMPARE(qRound(rot.height()), 50);
    }
    void estimateSecondsByMode() {
        using janus::ui::print_layout::estimateSeconds;
        using janus::ui::print_layout::LayoutMode;
        QCOMPARE(estimateSeconds(24, LayoutMode::Single), 24 * 30);
        QCOMPARE(estimateSeconds(3, LayoutMode::ContactSheet), 3 * 22);
        QCOMPARE(estimateSeconds(2, LayoutMode::NUp), 2 * 30);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(PrintLayout, PrintLayoutTest)
#include "PrintLayoutTest.moc"
