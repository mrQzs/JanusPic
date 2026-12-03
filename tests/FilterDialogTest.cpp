// 片5 滤镜库对话框底栏:重置全部(选中回原图/强度100/颗粒0/暗角0)、
// 「应用并另存为…」置另存意图并 accept、「应用」即 accept。

#include "FilterDialog.h"

#include <QtTest>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>

#include <memory>

namespace {
QImage makeGray() {
    QImage img(48, 36, QImage::Format_ARGB32);
    img.fill(QColor(120, 120, 120));
    return img;
}
FilterDialog* makeDialog() {
    // 预设名走真实 kLooks 之一即可;cube 文本/套用回调用最小桩。
    return new FilterDialog(
        makeGray(), {QStringLiteral("经典黑白")},
        [](const QString&) { return QStringLiteral("# stub cube"); },
        [](const QImage& src, const QString&, double) { return src; });
}
}  // namespace

class FilterDialogTest : public QObject {
    Q_OBJECT
private slots:
    void resetAllRestoresDefaults() {
        auto* dlg = makeDialog();
        auto* list = dlg->findChild<QListWidget*>();
        auto* strength = dlg->findChild<QSlider*>(QStringLiteral("filterStrength"));
        auto* grain = dlg->findChild<QSlider*>(QStringLiteral("filterGrain"));
        auto* vignette = dlg->findChild<QSlider*>(QStringLiteral("filterVignette"));
        QVERIFY(list && strength && grain && vignette);
        list->setCurrentRow(1);            // 选中预设(非原图)
        strength->setValue(40);
        grain->setValue(30);
        vignette->setValue(20);
        QVERIFY(!dlg->selectedCube().isEmpty());

        dlg->findChild<QPushButton*>(QStringLiteral("filterResetAll"))->click();
        QCOMPARE(list->currentRow(), 0);   // 回「原图」
        QVERIFY(dlg->selectedCube().isEmpty());
        QCOMPARE(strength->value(), 100);
        QCOMPARE(grain->value(), 0);
        QCOMPARE(vignette->value(), 0);
        delete dlg;
    }

    // B7-T4「调整…」:带着这一步的参数打开;撤回底就是这些参数,不是原图。
    void initialStateSelectsPresetAndSeedsUndo() {
        std::unique_ptr<FilterDialog> dlg(makeDialog());
        auto* strength = dlg->findChild<QSlider*>(QStringLiteral("filterStrength"));
        auto* undoBtn = dlg->findChild<QPushButton*>(QStringLiteral("filterUndo"));
        QVERIFY(strength && undoBtn);
        QVERIFY(dlg->selectedPreset().isEmpty());          // 原图
        dlg->setInitialState(QStringLiteral("经典黑白"), 60, 10, 20);
        QCOMPARE(dlg->selectedPreset(), QStringLiteral("经典黑白"));
        QCOMPARE(dlg->strength(), 0.6);
        QCOMPARE(dlg->grain(), 10);
        QCOMPARE(dlg->vignette(), 20);
        strength->setValue(90);
        QTest::qWait(300);                                 // 越过防抖,入撤销栈
        undoBtn->click();
        QCOMPARE(dlg->strength(), 0.6);
        undoBtn->click();                                  // 已到底:不回原图
        QCOMPARE(dlg->selectedPreset(), QStringLiteral("经典黑白"));
    }

    void applySaveAsSetsFlagAndAccepts() {
        auto* dlg = makeDialog();
        QVERIFY(!dlg->saveAsRequested());
        dlg->findChild<QPushButton*>(QStringLiteral("filterApplySaveAs"))->click();
        QVERIFY(dlg->saveAsRequested());
        QCOMPARE(dlg->result(), int(QDialog::Accepted));
        delete dlg;
    }

    void applyButtonAccepts() {
        auto* dlg = makeDialog();
        dlg->findChild<QPushButton*>(QStringLiteral("filterApply"))->click();
        QVERIFY(!dlg->saveAsRequested());
        QCOMPARE(dlg->result(), int(QDialog::Accepted));
        delete dlg;
    }

    // 片10b:三态段选互斥;选滤镜后原图态与结果态像素不同。
    void viewSegmentsToggleAndDiffer() {
        auto* dlg = makeDialog();
        auto* before = dlg->findChild<QPushButton*>(QStringLiteral("filterViewBefore"));
        auto* after = dlg->findChild<QPushButton*>(QStringLiteral("filterViewAfter"));
        auto* compare = dlg->findChild<QPushButton*>(QStringLiteral("filterViewCompare"));
        auto* preview = dlg->findChild<QLabel*>(QStringLiteral("filterPreview"));
        auto* list = dlg->findChild<QListWidget*>();
        QVERIFY(before && after && compare && preview && list);
        QVERIFY(after->isChecked());   // 默认结果态

        // 灰底套"经典黑白"结果仍是灰——改用颗粒制造像素差异。
        dlg->findChild<QSlider*>(QStringLiteral("filterGrain"))->setValue(80);
        QTest::qWait(300);             // 越过 debounce
        const QImage resultShot =
            preview->pixmap().toImage().convertToFormat(QImage::Format_ARGB32);
        before->click();
        const QImage baseShot =
            preview->pixmap().toImage().convertToFormat(QImage::Format_ARGB32);
        QVERIFY(baseShot != resultShot);
        compare->click();              // 对比态渲染不崩
        QVERIFY(!preview->pixmap().isNull());
        delete dlg;
    }

    // 片10b:撤销/重做——改状态 → undo 回默认 → redo 恢复。
    void undoRedoRoundTrip() {
        auto* dlg = makeDialog();
        auto* grain = dlg->findChild<QSlider*>(QStringLiteral("filterGrain"));
        auto* undoBtn = dlg->findChild<QPushButton*>(QStringLiteral("filterUndo"));
        auto* redoBtn = dlg->findChild<QPushButton*>(QStringLiteral("filterRedo"));
        auto* list = dlg->findChild<QListWidget*>();
        QVERIFY(grain && undoBtn && redoBtn && list);

        list->setCurrentRow(1);        // 选中预设滤镜
        QTest::qWait(300);             // 快照 1
        grain->setValue(45);
        QTest::qWait(300);             // 快照 2
        QVERIFY(!dlg->selectedCube().isEmpty());
        QCOMPARE(dlg->grain(), 45);

        undoBtn->click();              // 回快照 1(滤镜在,颗粒 0)
        QCOMPARE(dlg->grain(), 0);
        QVERIFY(!dlg->selectedCube().isEmpty());
        undoBtn->click();              // 回初始(原图,颗粒 0)
        QVERIFY(dlg->selectedCube().isEmpty());
        QCOMPARE(list->currentRow(), 0);

        redoBtn->click();              // 重做:滤镜恢复
        QVERIFY(!dlg->selectedCube().isEmpty());
        redoBtn->click();
        QCOMPARE(dlg->grain(), 45);
        delete dlg;
    }

    // Codex 片5中级项:同实例先另存 accept,再普通应用不残留 flag。
    void applyResetsStaleSaveAsFlag() {
        auto* dlg = makeDialog();
        dlg->findChild<QPushButton*>(QStringLiteral("filterApplySaveAs"))->click();
        QVERIFY(dlg->saveAsRequested());
        dlg->findChild<QPushButton*>(QStringLiteral("filterApply"))->click();
        QVERIFY(!dlg->saveAsRequested());
        delete dlg;
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(FilterDialog, FilterDialogTest)
#include "FilterDialogTest.moc"
