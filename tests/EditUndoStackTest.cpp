// 片U1:全局编辑撤销栈(快照 + 字节预算)纯逻辑测试。
// 模型:状态序列 + 游标;pushState 截断 redo 链;预算只计历史帧
// (游标帧与显示帧 QImage 隐式共享,非额外驻留),超出从最老丢起。

#include "EditUndoStack.h"

#include <QtTest>
#include <QImage>
#include <limits>

using janus::core::EditUndoStack;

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

    void baseStateReturnsOriginalAcrossEdits() {
        // 片F5:基态 = 开图原帧,编辑/撤销/重做只移游标,不动 states[0]。
        EditUndoStack s;
        QVERIFY(s.baseState().isNull());          // 空栈无基态
        s.reset(tile(Qt::blue));
        QCOMPARE(probe(s.baseState()), QColor(Qt::blue).rgba());
        s.pushState(tile(Qt::red));
        s.pushState(tile(Qt::green));
        QCOMPARE(probe(s.baseState()), QColor(Qt::blue).rgba());   // 多次编辑后仍是原帧
        s.undo();
        QCOMPARE(probe(s.baseState()), QColor(Qt::blue).rgba());   // 撤销后不变
        s.clear();
        QVERIFY(s.baseState().isNull());          // 关文档后无基态
    }

    void originalRetainedUntilBaseEvicted() {
        // Codex 复核高危 1:预算逐出会丢弃 states[0](开图原帧),此后 baseState() 不再是
        // 原图,但 canUndo() 仍可为真——originalRetained() 必须转假,供对比侧禁用,绝不拿
        // 错误 before 冒充原图。用 600B 预算(8×8 ARGB32≈256B/帧)连推四编辑触发逐出。
        EditUndoStack s(600);
        s.reset(tile(Qt::blue));
        QVERIFY(s.originalRetained());            // 原图在栈底
        s.pushState(tile(Qt::red));
        QVERIFY(s.originalRetained());
        s.pushState(tile(Qt::green));
        s.pushState(tile(Qt::yellow));
        s.pushState(tile(Qt::cyan));              // 逐出触发:blue 基态被丢弃
        QVERIFY(s.canUndo());                     // 仍可撤销(游标>0)
        QVERIFY(!s.originalRetained());           // 但原图已逐出 → 对比不可用
        QVERIFY(probe(s.baseState()) != QColor(Qt::blue).rgba());   // first() 已非原图

        s.reset(tile(Qt::magenta));               // 换图:原图重新在栈底
        QVERIFY(s.originalRetained());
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
    void backingKeepsOriginalRecoverableWithoutResidentPixels() {
        EditUndoStack s;
        QVERIFY(s.reset(tile(Qt::blue)));
        auto base = s.currentLease();
        const auto backing = janus::core::ExactImageBacking::create(base.image);
        QVERIFY(backing.succeeded());
        QVERIFY(s.attachBacking(base.id, base.storageEpoch, backing.backing));
        QVERIFY(!s.attachBacking(base.id, base.storageEpoch, backing.backing));
        base = s.currentLease();
        QVERIFY(s.releaseCpu(base.id, base.storageEpoch));
        QVERIFY(!s.releaseCpu(base.id, base.storageEpoch));
        QVERIFY(s.originalRetained());
        QVERIFY(s.baseState().isNull());
        QVERIFY(s.originalLease().backing);
        QVERIFY(s.pushState(tile(Qt::red)));
        const auto current = s.currentStateId();
        QVERIFY(s.canUndo());
        QVERIFY(s.undo().isNull());
        QCOMPARE(s.currentStateId(), current);
        const auto restored = backing.backing->materialize();
        QVERIFY(restored.succeeded());
        QVERIFY(s.commitMove(current, base.id, restored.image));
        QCOMPARE(s.currentStateId(), base.id);
        QCOMPARE(probe(s.currentLease().image), QColor(Qt::blue).rgba());
        QVERIFY(!s.commitMove(current, base.id, restored.image));
    }
    void stateIdsNeverReuseAfterTruncateClearOrReset() {
        EditUndoStack s;
        QVERIFY(s.reset(tile(Qt::blue)));
        const auto base = s.currentStateId();
        QVERIFY(s.pushState(tile(Qt::red)));
        const auto discarded = s.currentStateId();
        s.undo();
        QVERIFY(s.pushState(tile(Qt::green)));
        QVERIFY(s.currentStateId() > discarded);
        QVERIFY(!s.lease(discarded).isValid());
        s.clear();
        QVERIFY(s.reset(tile(Qt::yellow)));
        QVERIFY(s.currentStateId() > discarded);
        QVERIFY(!s.lease(base).isValid());
        const auto beforeReset = s.currentStateId();
        QVERIFY(s.reset(tile(Qt::cyan)));
        QVERIFY(s.currentStateId() > beforeReset);
    }
    void backingAdmissionCannotEvictCurrentAndRollbackIsAtomic() {
        EditUndoStack s;
        QVERIFY(s.reset(tile(Qt::blue)));
        const auto base = s.currentLease();
        const auto baseBacking = janus::core::ExactImageBacking::create(base.image);
        QVERIFY(baseBacking.succeeded());
        QVERIFY(s.pushState(tile(Qt::red)));
        const auto current = s.currentLease();
        const auto currentBacking = janus::core::ExactImageBacking::create(current.image);
        QVERIFY(currentBacking.succeeded());
        s.setBackingBudgetBytes(currentBacking.backing->storedBytes());
        QVERIFY(s.attachBacking(current.id, current.storageEpoch, currentBacking.backing));
        const auto states = s.stateIds();
        QVERIFY(!s.attachBacking(base.id, base.storageEpoch, baseBacking.backing));
        QCOMPARE(s.stateIds(), states);
        QCOMPARE(s.currentStateId(), current.id);
        QVERIFY(s.originalRetained());
        s.setBudgetBytes(std::numeric_limits<qint64>::max());
        QCOMPARE(s.historyCpuBytes(), qint64(base.image.sizeInBytes()));
        s.setBackingBudgetBytes(-1);
        QCOMPARE(s.stateCount(), 1);
        QCOMPARE(s.currentStateId(), current.id);
        QCOMPARE(s.backingBytes(), currentBacking.backing->storedBytes());
        s.setBudgetBytes(-1);
        QCOMPARE(s.stateCount(), 1);
    }
    void undoAccountsForFormerCurrentAndEvictsOversizedRedo() {
        EditUndoStack s(512);
        QVERIFY(s.reset(tile(Qt::blue, 8))); // 256-byte base fits the history budget
        QVERIFY(s.pushState(tile(Qt::red, 64))); // large current is protected
        QVERIFY(s.canUndo());
        QCOMPARE(probe(s.undo()), QColor(Qt::blue).rgba());
        QVERIFY(!s.canRedo()); // the 16 KiB former current is now over budget
        QCOMPARE(s.stateCount(), 1);
        QVERIFY(s.historyCpuBytes() <= s.budgetBytes());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(EditUndoStack, EditUndoStackTest)
#include "EditUndoStackTest.moc"
