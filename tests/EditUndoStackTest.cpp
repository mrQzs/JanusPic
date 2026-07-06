// 片U1:全局编辑撤销栈(快照 + 字节预算)纯逻辑测试。
// 模型:状态序列 + 游标;pushState 截断 redo 链;预算只计历史帧
// (游标帧与显示帧 QImage 隐式共享,非额外驻留),超出从最老丢起。

#include "EditUndoStack.h"

#include <QtTest>
#include <QImage>

using janus::ui::EditUndoStack;

namespace {

// 单色小图:颜色即身份,断言按左上角像素辨认状态。
QImage tile(QColor c, int side = 8) {
    QImage img(side, side, QImage::Format_ARGB32);
    img.fill(c);
    return img;
}

QRgb probe(const QImage& img) { return img.pixel(0, 0); }

}  // namespace

class EditUndoStackTest : public QObject {
    Q_OBJECT
private slots:
    void freshStackHasNothing() {
        EditUndoStack s;
        QVERIFY(!s.canUndo());
        QVERIFY(!s.canRedo());
        QCOMPARE(s.stateCount(), 0);
    }

    void pushUndoRedoRoundtrip() {
        EditUndoStack s;
        s.reset(tile(Qt::blue));            // 开图基态
        QVERIFY(!s.canUndo());
        s.pushState(tile(Qt::red));         // 编辑 1
        s.pushState(tile(Qt::green));       // 编辑 2
        QVERIFY(s.canUndo());
        QVERIFY(!s.canRedo());

        QCOMPARE(probe(s.undo()), QColor(Qt::red).rgba());
        QCOMPARE(probe(s.undo()), QColor(Qt::blue).rgba());
        QVERIFY(!s.canUndo());              // 到底:基态不可再撤
        QVERIFY(s.canRedo());

        QCOMPARE(probe(s.redo()), QColor(Qt::red).rgba());
        QCOMPARE(probe(s.redo()), QColor(Qt::green).rgba());
        QVERIFY(!s.canRedo());
    }

    void newEditTruncatesRedoChain() {
        EditUndoStack s;
        s.reset(tile(Qt::blue));
        s.pushState(tile(Qt::red));
        s.undo();                            // 回蓝,红在 redo 链
        s.pushState(tile(Qt::yellow));       // 新编辑作废 redo
        QVERIFY(!s.canRedo());
        QCOMPARE(probe(s.undo()), QColor(Qt::blue).rgba());
    }

    void resetDropsHistoryToSingleBase() {
        EditUndoStack s;
        s.reset(tile(Qt::blue));
        s.pushState(tile(Qt::red));
        s.reset(tile(Qt::cyan));             // 切图:全部历史作废
        QVERIFY(!s.canUndo());
        QVERIFY(!s.canRedo());
        QCOMPARE(s.stateCount(), 1);
    }

    void clearEmptiesEverything() {
        EditUndoStack s;
        s.reset(tile(Qt::blue));
        s.pushState(tile(Qt::red));
        s.clear();                           // 关文档
        QVERIFY(!s.canUndo());
        QVERIFY(!s.canRedo());
        QCOMPARE(s.stateCount(), 0);
    }

    void nullOrEmptyPushIsIgnored() {
        EditUndoStack s;
        s.reset(tile(Qt::blue));
        s.pushState(QImage());               // 防御:空图不产生状态
        QVERIFY(!s.canUndo());
        QCOMPARE(s.stateCount(), 1);
        s.reset(QImage());                   // 空基态等价 clear
        QCOMPARE(s.stateCount(), 0);
    }

    void budgetEvictsOldestButKeepsCurrent() {
        // 8×8 ARGB32 = 256B/帧。预算 600B ≈ 容 2 帧历史;连推 4 个编辑后
        // 最老历史被逐出,undo 链变短,但当前帧与最近历史必须完好。
        EditUndoStack s(600);
        s.reset(tile(Qt::blue));
        s.pushState(tile(Qt::red));
        s.pushState(tile(Qt::green));
        s.pushState(tile(Qt::yellow));
        s.pushState(tile(Qt::cyan));         // 当前
        QVERIFY(s.canUndo());
        // 逐出后可撤级数 < 4(具体级数由预算决定,不钉死实现细节)
        int undoSteps = 0;
        while (s.canUndo()) { s.undo(); ++undoSteps; }
        QVERIFY2(undoSteps >= 1 && undoSteps < 4,
                 qPrintable(QStringLiteral("undo 级数 %1").arg(undoSteps)));
        // 撤到底后 redo 全程可回到最新帧(链中间不许有洞)
        QRgb last = 0;
        while (s.canRedo()) last = probe(s.redo());
        QCOMPARE(last, QColor(Qt::cyan).rgba());
    }

    void budgetNeverDropsCursorState() {
        // 预算小于单帧:也必须保住游标帧(当前状态不可破坏),只是无历史。
        EditUndoStack s(1);
        s.reset(tile(Qt::blue));
        s.pushState(tile(Qt::red));
        QVERIFY(!s.canUndo());               // 历史全逐出
        QCOMPARE(s.stateCount(), 1);         // 仅剩当前帧
        QVERIFY(!s.canRedo());
    }
};

QTEST_GUILESS_MAIN(EditUndoStackTest)
#include "EditUndoStackTest.moc"
