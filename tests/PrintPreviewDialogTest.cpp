// P23 打印工作台：版式切换联动页数/摘要、页码导航、边距联动锁、
// 恢复默认、PDF 导出落盘（预览与打印共用渲染路径的可观察出口）。

#include "PrintPreviewDialog.h"

#include <QtTest>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTemporaryDir>

using janus::ui::PrintPreviewDialog;

namespace {

QString writeImage(const QDir& dir, const QString& name, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(90, 140, 60));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

}  // namespace

class PrintPreviewDialogTest : public QObject {
    Q_OBJECT
private slots:
    void layoutModesDrivePageCountAndSummary();
    void marginLockAndPresets();
    void pdfExportWritesFile();
    void initialOptionsSeedControls();
    void asymmetricMarginsDisableLock();
    void resetRestoresInjectedBaseline();
    void nonIntegerMarginNormalized();
};

void PrintPreviewDialogTest::layoutModesDrivePageCountAndSummary() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QStringList paths;
    for (int i = 0; i < 6; ++i)
        paths << writeImage(dir, QStringLiteral("img%1.png").arg(i), 400, 300);

    PrintPreviewDialog dlg(paths, 0);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));

    // 单张：6 图 → 6 页。
    auto* sumPages = dlg.findChild<QLabel*>(QStringLiteral("printSumPages"));
    auto* pageLabel = dlg.findChild<QLabel*>(QStringLiteral("printPageLabel"));
    QVERIFY(sumPages); QVERIFY(pageLabel);
    QCOMPARE(sumPages->text(), QStringLiteral("6"));
    QCOMPARE(pageLabel->text(), QStringLiteral("第 1 页 / 共 6 页"));

    // 页码导航。
    auto* next = dlg.findChild<QPushButton*>(QStringLiteral("printNextPage"));
    auto* last = dlg.findChild<QPushButton*>(QStringLiteral("printLastPage"));
    QVERIFY(next); QVERIFY(last);
    next->click();
    QCOMPARE(pageLabel->text(), QStringLiteral("第 2 页 / 共 6 页"));
    last->click();
    QCOMPARE(pageLabel->text(), QStringLiteral("第 6 页 / 共 6 页"));
    QVERIFY(!next->isEnabled());

    // 多版 4 → 2 页；摘要"多版 · 4 图/页"。
    auto* layNup = dlg.findChild<QPushButton*>(QStringLiteral("printLayout1"));
    QVERIFY(layNup);
    layNup->click();
    QCOMPARE(sumPages->text(), QStringLiteral("2"));
    auto* sumLayout = dlg.findChild<QLabel*>(QStringLiteral("printSumLayout"));
    QVERIFY(sumLayout);
    QCOMPARE(sumLayout->text(), QStringLiteral("多版 · 4 图/页"));
    // 每页张数 9 → 1 页。
    auto* nup9 = dlg.findChild<QPushButton*>(QStringLiteral("printNup9"));
    QVERIFY(nup9);
    nup9->click();
    QCOMPARE(sumPages->text(), QStringLiteral("1"));

    // 联系表：A4 纵向默认边距 5 列 → 5×10 = 50 格 → 1 页。
    auto* layContact = dlg.findChild<QPushButton*>(QStringLiteral("printLayout2"));
    QVERIFY(layContact);
    layContact->click();
    QCOMPARE(sumLayout->text(), QStringLiteral("联系表 · 5 × 10"));
    QCOMPARE(sumPages->text(), QStringLiteral("1"));

    // 横向翻转 N-up 网格不崩且摘要仍一致。
    auto* oriLandscape = dlg.findChild<QPushButton*>(QStringLiteral("printOri1"));
    QVERIFY(oriLandscape);
    oriLandscape->click();
    QVERIFY(sumPages->text().toInt() >= 1);

    // 离屏视觉核对。
    if (const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR"); !snapDir.isEmpty()) {
        layContact->click();
        auto* markNum = dlg.findChild<QCheckBox*>(QStringLiteral("printMarkNum"));
        auto* markName = dlg.findChild<QCheckBox*>(QStringLiteral("printMarkName"));
        auto* markCrop = dlg.findChild<QCheckBox*>(QStringLiteral("printMarkCrop"));
        markNum->setChecked(true);
        markName->setChecked(true);
        markCrop->setChecked(true);
        QTest::qWait(150);
        dlg.grab().save(QString::fromLocal8Bit(snapDir)
                        + QStringLiteral("/printdialog_offscreen.png"));
    }
}

void PrintPreviewDialogTest::marginLockAndPresets() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString one = writeImage(dir, QStringLiteral("a.png"), 400, 300);

    PrintPreviewDialog dlg({one}, 0);
    auto* mT = dlg.findChild<QSpinBox*>(QStringLiteral("printMarginTop"));
    auto* mB = dlg.findChild<QSpinBox*>(QStringLiteral("printMarginBottom"));
    auto* lock = dlg.findChild<QPushButton*>(QStringLiteral("printMarginLock"));
    QVERIFY(mT); QVERIFY(mB); QVERIFY(lock);
    QCOMPARE(mT->value(), 12);

    // 联动锁开：改一处四向齐变。
    QVERIFY(lock->isChecked());
    mT->setValue(20);
    QCOMPARE(mB->value(), 20);
    // 解锁：只改单边。
    lock->setChecked(false);
    mT->setValue(8);
    QCOMPARE(mB->value(), 20);

    // 预设 chips："窄" → 全 6。
    auto* narrow = dlg.findChild<QPushButton*>(QStringLiteral("printMargin窄"));
    QVERIFY(narrow);
    narrow->click();
    QCOMPARE(mT->value(), 6);
    QCOMPARE(mB->value(), 6);

    // 恢复默认 → 12 全向 + 单张版式。
    auto* reset = dlg.findChild<QPushButton*>(QStringLiteral("printResetDefaults"));
    QVERIFY(reset);
    reset->click();
    QCOMPARE(mT->value(), 12);
    auto* sumLayout = dlg.findChild<QLabel*>(QStringLiteral("printSumLayout"));
    QVERIFY(sumLayout);
    QCOMPARE(sumLayout->text(), QStringLiteral("单张 · 1 图/页"));
}

void PrintPreviewDialogTest::pdfExportWritesFile() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QStringList paths;
    for (int i = 0; i < 4; ++i)
        paths << writeImage(dir, QStringLiteral("p%1.png").arg(i), 300, 200);

    PrintPreviewDialog dlg(paths, 0);
    // 多版 4 + 序号/文件名标记 → 1 页 PDF。
    dlg.findChild<QPushButton*>(QStringLiteral("printLayout1"))->click();
    dlg.findChild<QCheckBox*>(QStringLiteral("printMarkNum"))->setChecked(true);
    dlg.findChild<QCheckBox*>(QStringLiteral("printMarkName"))->setChecked(true);

    const QString pdf = dir.absoluteFilePath(QStringLiteral("out.pdf"));
    QVERIFY(dlg.exportPdfTo(pdf));
    QVERIFY(QFile::exists(pdf));
    QVERIFY(QFileInfo(pdf).size() > 1000);   // 有实际内容

    // 台面渲染最小像素断言:纸面上有图像内容(非全白)。
    auto* sheet = dlg.findChild<QWidget*>(QStringLiteral("printSheet"));
    QVERIFY(sheet);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));
    const QImage frame = sheet->grab().toImage();
    qint64 green = 0;
    for (int y = 0; y < frame.height(); y += 4) {
        for (int x = 0; x < frame.width(); x += 4) {
            const QColor c = frame.pixelColor(x, y);
            if (c.green() > c.red() + 20 && c.green() > c.blue() + 20) ++green;
        }
    }
    QVERIFY2(green > 10, "台面应渲染出绿色测试图内容");
}

void PrintPreviewDialogTest::initialOptionsSeedControls() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QStringList paths;
    for (int i = 0; i < 6; ++i)
        paths << writeImage(dir, QStringLiteral("s%1.png").arg(i), 400, 300);

    // F06 片1：注入一套非默认选项，验证工作台构造时各控件初值跟随。
    PrintPreviewDialog::Options seed;
    seed.paperIndex = 4;          // Letter
    seed.landscape = true;
    seed.layout = janus::ui::print_layout::LayoutMode::NUp;
    seed.nupCount = 9;
    seed.marginTop = seed.marginLeft = seed.marginRight = seed.marginBottom = 20;
    seed.copies = 3;
    seed.grayscale = true;
    seed.sharpen = 2;

    PrintPreviewDialog dlg(paths, 0, QImage(), seed);
    dlg.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dlg));

    // options() 反映注入值。
    QCOMPARE(dlg.options().paperIndex, 4);
    QVERIFY(dlg.options().landscape);
    QCOMPARE(dlg.options().copies, 3);

    // 控件初值跟随 m_opt。
    QCOMPARE(dlg.findChild<QComboBox*>(QStringLiteral("printPaperSel"))
                 ->currentIndex(), 4);
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("printOri1"))->isChecked());
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("printLayout1"))
                ->isChecked());
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("printNup9"))->isChecked());
    QCOMPARE(dlg.findChild<QSpinBox*>(QStringLiteral("printCopies"))->value(), 3);
    QCOMPARE(dlg.findChild<QSpinBox*>(QStringLiteral("printMarginTop"))->value(),
             20);
    // 四边对称 → 联动锁默认开启。
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("printMarginLock"))
                ->isChecked());
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("printColor1"))
                ->isChecked());   // 灰度
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("printSharpen2"))
                ->isChecked());   // 高锐化

    // 多版 9：6 图 → 1 页，摘要联动正确。
    QCOMPARE(dlg.findChild<QLabel*>(QStringLiteral("printSumPages"))->text(),
             QStringLiteral("1"));
}

void PrintPreviewDialogTest::asymmetricMarginsDisableLock() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString one = writeImage(dir, QStringLiteral("a.png"), 400, 300);

    // 注入非对称边距（模拟持久化恢复）：联动锁应默认关闭，改一边不牵连其它。
    PrintPreviewDialog::Options seed;
    seed.marginTop = 10; seed.marginLeft = 20;
    seed.marginRight = 30; seed.marginBottom = 40;
    PrintPreviewDialog dlg({one}, 0, QImage(), seed);

    auto* lock = dlg.findChild<QPushButton*>(QStringLiteral("printMarginLock"));
    auto* mT = dlg.findChild<QSpinBox*>(QStringLiteral("printMarginTop"));
    auto* mB = dlg.findChild<QSpinBox*>(QStringLiteral("printMarginBottom"));
    QVERIFY(lock); QVERIFY(mT); QVERIFY(mB);
    QVERIFY(!lock->isChecked());
    QCOMPARE(mT->value(), 10);
    QCOMPARE(mB->value(), 40);

    // 联动关闭：改上边距不影响下边距。
    mT->setValue(15);
    QCOMPARE(mB->value(), 40);
}

void PrintPreviewDialogTest::resetRestoresInjectedBaseline() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString one = writeImage(dir, QStringLiteral("a.png"), 400, 300);

    // baseline（设置页默认）：Letter / 横向 / 5 份 / 边距 8。
    PrintPreviewDialog::Options baseline;
    baseline.paperIndex = 4;
    baseline.landscape = true;
    baseline.copies = 5;
    baseline.marginTop = baseline.marginLeft =
        baseline.marginRight = baseline.marginBottom = 8;
    // initial（上次值）与 baseline 不同。
    PrintPreviewDialog::Options initial;
    initial.paperIndex = 2;   // A4
    initial.copies = 1;

    PrintPreviewDialog dlg({one}, 0, QImage(), initial, baseline);
    auto* paper  = dlg.findChild<QComboBox*>(QStringLiteral("printPaperSel"));
    auto* copies = dlg.findChild<QSpinBox*>(QStringLiteral("printCopies"));
    auto* reset  = dlg.findChild<QPushButton*>(QStringLiteral("printResetDefaults"));
    QVERIFY(paper); QVERIFY(copies); QVERIFY(reset);

    // 初始反映 initial（上次值），非 baseline。
    QCOMPARE(paper->currentIndex(), 2);
    QCOMPARE(copies->value(), 1);

    // 用户改动后点「恢复默认」→ 回到 baseline（设置页默认），而非出厂 Options{}。
    copies->setValue(9);
    reset->click();
    QCOMPARE(paper->currentIndex(), 4);   // Letter（baseline）
    QCOMPARE(copies->value(), 5);
    QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("printOri1"))->isChecked());
    QCOMPARE(dlg.options().paperIndex, 4);
    QCOMPARE(dlg.options().copies, 5);
    QVERIFY(dlg.options().landscape);
}

void PrintPreviewDialogTest::nonIntegerMarginNormalized() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString one = writeImage(dir, QStringLiteral("a.png"), 400, 300);

    // 手改配置可能带小数边距：控件四舍五入显示，m_opt 须归一到同一整数，
    // 保证 options()/渲染与 UI 一致（Codex 复核）。
    PrintPreviewDialog::Options seed;
    seed.marginTop = seed.marginLeft = seed.marginRight = seed.marginBottom = 12.7;
    PrintPreviewDialog dlg({one}, 0, QImage(), seed);
    auto* mT = dlg.findChild<QSpinBox*>(QStringLiteral("printMarginTop"));
    QVERIFY(mT);
    QCOMPARE(mT->value(), 13);
    QCOMPARE(dlg.options().marginTop, 13.0);
    QCOMPARE(dlg.options().marginBottom, 13.0);
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(PrintPreviewDialog, PrintPreviewDialogTest)
#include "PrintPreviewDialogTest.moc"
