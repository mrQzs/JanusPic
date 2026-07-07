// 片F2a/F2b:看图窗文件整理三件套(重命名/复制到/移动到)端到端测试。
// 真实 MainWindow + 临时目录真实文件;模态对话框用 QTimer 驱动器在 exec 嵌套
// 事件循环里代点(先例 QuickSaveE2ETest::overwriteConfirmOffersThreeChoices)。
#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, QColor color = QColor(30, 120, 220)) {
    QImage image(160, 120, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) {
        qFatal("failed to write test image: %s", qPrintable(path));
    }
    return path;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& defaultValue = {}) const override {
        return values.value(key, defaultValue);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}

    QHash<QString, QVariant> values;
};

// 重命名对话框驱动器:等 renameInputDialog 成为活动模态框,填新名并按 OK。
void driveRenameDialog(QWidget* parent, const QString& newName) {
    auto* driver = new QTimer(parent);
    driver->setInterval(50);
    QObject::connect(driver, &QTimer::timeout, driver, [driver, newName] {
        QWidget* m = QApplication::activeModalWidget();
        if (!m || m->objectName() != QStringLiteral("renameInputDialog")) return;
        auto* dlg = qobject_cast<QInputDialog*>(m);
        if (!dlg) return;
        dlg->setTextValue(newName);
        auto* box = dlg->findChild<QDialogButtonBox*>();
        QPushButton* ok = box ? box->button(QDialogButtonBox::Ok) : nullptr;
        if (!ok) return;
        ok->click();
        driver->stop();
        driver->deleteLater();
    });
    driver->start();
}

// 警告框驱动器:等任意 QMessageBox 模态框出现,记录并关闭(校验被拒路径)。
void dismissNextWarning(QWidget* parent, bool* sawWarning) {
    auto* driver = new QTimer(parent);
    driver->setInterval(50);
    QObject::connect(driver, &QTimer::timeout, driver, [driver, sawWarning] {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box) return;
        *sawWarning = true;
        box->close();
        driver->stop();
        driver->deleteLater();
    });
    driver->start();
}

// 状态栏末尾缩放百分比(先例 MainWindowSessionTest::statusPct)。
int statusPct(janus::ui::MainWindow& window) {
    static const QRegularExpression pctRe(QStringLiteral("(\\d+)%\\s*$"));
    const auto m = pctRe.match(window.statusBar()->currentMessage());
    return m.hasMatch() ? m.captured(1).toInt() : -1;
}

QAction* findActionByName(janus::ui::MainWindow& window, const QString& objectName) {
    return window.findChild<QAction*>(objectName);
}

}  // namespace

class MainWindowFileOpsTest : public QObject {
    Q_OBJECT
private slots:
    // 片F2a:重命名
    void renameUpdatesDocumentAndNavigator();
    void renameRejectsInvalidAndDuplicate();
    void renameMigratesViewMemory();
};

// F2 重命名成功路:currentPath 切到新路径,旧文件消失,导航 entries 含新名,
// 标题同步为新文件名。
void MainWindowFileOpsTest::renameUpdatesDocumentAndNavigator() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    QAction* renameAct = findActionByName(window, QStringLiteral("actFileRename"));
    QVERIFY2(renameAct, "文件菜单缺少重命名动作(actFileRename)");
    QCOMPARE(renameAct->shortcut(), QKeySequence(Qt::Key_F2));
    QTRY_VERIFY_WITH_TIMEOUT(renameAct->isEnabled(), 5000);

    driveRenameDialog(&window, QStringLiteral("renamed.png"));
    renameAct->trigger();

    const QString newPath = dir.absoluteFilePath(QStringLiteral("renamed.png"));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), newPath, 5000);
    QVERIFY(!QFile::exists(pathA));
    QVERIFY(QFile::exists(newPath));
    QVERIFY(ctx.navigator()->entries().contains(newPath));
    QTRY_VERIFY_WITH_TIMEOUT(
        window.windowTitle().contains(QStringLiteral("renamed.png")), 5000);
}

// 校验路:空名/非法字符/同名已存在均被拒(弹警告,不改盘上文件,不覆盖)。
void MainWindowFileOpsTest::renameRejectsInvalidAndDuplicate() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));
    const QString pathB = writeImage(dir, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    QAction* renameAct = findActionByName(window, QStringLiteral("actFileRename"));
    QVERIFY(renameAct);
    QTRY_VERIFY_WITH_TIMEOUT(renameAct->isEnabled(), 5000);

    const auto rejectCase = [&](const QString& badName) {
        bool sawWarning = false;
        driveRenameDialog(&window, badName);
        dismissNextWarning(&window, &sawWarning);
        renameAct->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(sawWarning, 5000);
        // 被拒:当前文档与盘上文件均不变。
        QCOMPARE(ctx.document()->currentPath(), pathA);
        QVERIFY(QFile::exists(pathA));
        QVERIFY(QFile::exists(pathB));
    };

    rejectCase(QStringLiteral(" "));         // 空名(trim 后为空)
    rejectCase(QStringLiteral("a?b.png"));   // 非法字符
    rejectCase(QStringLiteral("b.png"));     // 同名已存在:提示且不覆盖

    // b.png 内容未被覆盖(仍为红色测试图)。
    QCOMPARE(QImage(pathB).pixelColor(5, 5), QColor(200, 60, 60));
}

// P13d 记忆迁移:放大到 125% 后重命名,新路径应还原 125%(未迁移则回落
// 默认 1:1=100%:重命名走 close→open,clearImage 丢前态,锁定沿用不生效)。
void MainWindowFileOpsTest::renameMigratesViewMemory() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

    FakeConfig cfg;   // 每图记忆默认开
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    QAction* zoomInAct = nullptr;
    for (QAction* a : window.findChildren<QAction*>())
        if (a->text() == QStringLiteral("放大")) { zoomInAct = a; break; }
    QVERIFY(zoomInAct);
    zoomInAct->trigger();   // 160x120 小图默认 1:1,放大一档 → 125%
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 125, 5000);

    QAction* renameAct = findActionByName(window, QStringLiteral("actFileRename"));
    QVERIFY(renameAct);
    QTRY_VERIFY_WITH_TIMEOUT(renameAct->isEnabled(), 5000);
    driveRenameDialog(&window, QStringLiteral("kept.png"));
    renameAct->trigger();

    const QString newPath = dir.absoluteFilePath(QStringLiteral("kept.png"));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), newPath, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("kept.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 125);   // 记忆已随重命名迁移
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    MainWindowFileOpsTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MainWindowFileOpsTest.moc"
