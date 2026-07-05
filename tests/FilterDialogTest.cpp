// 片5 滤镜库对话框底栏:重置全部(选中回原图/强度100/颗粒0/暗角0)、
// 「应用并另存为…」置另存意图并 accept、「应用」即 accept。

#include "FilterDialog.h"

#include <QtTest>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>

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

QTEST_MAIN(FilterDialogTest)
#include "FilterDialogTest.moc"
