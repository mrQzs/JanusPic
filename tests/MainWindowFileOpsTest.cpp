// 片F2a/F2b:看图窗文件整理三件套(重命名/复制到/移动到)端到端测试。
// 真实 MainWindow + 临时目录真实文件;模态对话框用 QTimer 驱动器在 exec 嵌套
// 事件循环里代点(先例 QuickSaveE2ETest::overwriteConfirmOffersThreeChoices)。
#include "janus/ui/MainWindow.h"
#include <QHash>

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
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QStandardPaths>
#include <QPushButton>
#include <QRegularExpression>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>

#include <functional>
#include <memory>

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

// 模态框驱动器公共骨架:act 返回 true 表示已处理完毕。Codex 低级修正:加
// deadline 兜底(约 6s),超时强关当前模态框防止卡死 exec 嵌套循环直到
// ctest 全局超时——随后测试在断言处正常失败。
void startModalDriver(QWidget* parent, std::function<bool()> act) {
    auto* driver = new QTimer(parent);
    driver->setInterval(50);
    auto ticks = std::make_shared<int>(0);
    QObject::connect(driver, &QTimer::timeout, driver, [driver, act, ticks] {
        if (++*ticks > 120) {   // ~6s 未命中:强关脱困,交给断言报失败
            if (QWidget* m = QApplication::activeModalWidget()) m->close();
            driver->stop();
            driver->deleteLater();
            return;
        }
        if (!act()) return;
        driver->stop();
        driver->deleteLater();
    });
    driver->start();
}

// 重命名对话框驱动器(B2-11 品牌框):等 renameInputDialog 成为活动模态框,在主干
// 输入框里填新名(连本扩展名一起填也行,框会去掉重复的)并按「重命名」。
void driveRenameDialog(QWidget* parent, const QString& newName) {
    startModalDriver(parent, [newName]() -> bool {
        QWidget* m = QApplication::activeModalWidget();
        if (!m || m->objectName() != QStringLiteral("renameInputDialog")) return false;
        auto* stem = m->findChild<QLineEdit*>(QStringLiteral("renameStem"));
        auto* ok = m->findChild<QPushButton*>(QStringLiteral("renameAccept"));
        if (!stem || !ok) return false;
        stem->setText(newName);
        ok->click();
        return true;
    });
}

// 不合法的新名留在框里:「重命名」变灰或按下后框仍开着并给出原因;记录后按取消。
void driveRejectedRename(QWidget* parent, const QString& newName, bool* rejected) {
    startModalDriver(parent, [newName, rejected]() -> bool {
        QWidget* m = QApplication::activeModalWidget();
        if (!m || m->objectName() != QStringLiteral("renameInputDialog")) return false;
        auto* stem = m->findChild<QLineEdit*>(QStringLiteral("renameStem"));
        auto* ok = m->findChild<QPushButton*>(QStringLiteral("renameAccept"));
        auto* cancel = m->findChild<QPushButton*>(QStringLiteral("renameCancel"));
        if (!stem || !ok || !cancel) return false;
        stem->setText(newName);
        if (ok->isEnabled()) ok->click();   // 同名在确认时才查
        *rejected = m->isVisible() && !ok->isEnabled();
        cancel->click();
        return true;
    });
}

// 警告框驱动器:等静态 QMessageBox::warning(无 objectName)出现,记录并
// 关闭。只认无名框,避免与指名框驱动器(answerBoxNamed/driveConflictBox)
// 抢同一个模态框。
void dismissNextWarning(QWidget* parent, bool* sawWarning) {
    startModalDriver(parent, [sawWarning]() -> bool {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box || !box->objectName().isEmpty()) return false;
        *sawWarning = true;
        box->close();
        return true;
    });
}

// 指名 QMessageBox 驱动器:等 objectName 匹配的框,按标准按钮回应(Yes/No);
// button 为 NoButton 时 close()(走默认拒绝路径)。
void answerBoxNamed(QWidget* parent, const QString& objectName,
                    QMessageBox::StandardButton button, bool* saw) {
    startModalDriver(parent, [objectName, button, saw]() -> bool {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        if (!box || box->objectName() != objectName) return false;
        if (saw) *saw = true;
        if (button == QMessageBox::NoButton) {
            box->close();
        } else if (QAbstractButton* b = box->button(button)) {
            b->click();
        } else {
            box->close();
        }
        return true;
    });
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
    void renameKeepsTheExtension();             // B2-11:扩展名固定,不再单独确认
    void renameCaseOnlySucceeds();              // Codex 中级:仅改大小写放行
    void renameLockedFileRecovers();            // Codex 低级:失败恢复路径

    // 片F2b:复制到 / 移动到
    void copyToFolderKeepsSourceAndCurrent();
    void moveToFolderSwitchesToNeighbor();
    void transferConflictThreeChoices();
    void transferAutoRenamesWhenConfirmOff();
    void transferToCurrentDirRejected();
    void transferDialogOffersRecentTargets();   // B2-11:复制 / 移动对话框与最近目标
    void moveLockedSourceRollsBack();           // Codex 低级:回滚不留两处

    // 片F4:设为壁纸菜单接线(不触发真实设置,系统调用留手测)
    void wallpaperMenuEnablesWithDocument();
    // 片F4a Codex 复核补充:dryRun 缝下验证取帧朝向与样式绑定
    void wallpaperDryRunUsesOrientedFrame();
    void wallpaperDryRunBindsEachStyle();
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

    bool stray = false;                       // 成功路径不该有任何警告框
    dismissNextWarning(&window, &stray);      // 防挂器:意外警告关掉并记录
    driveRenameDialog(&window, QStringLiteral("renamed.png"));
    renameAct->trigger();

    const QString newPath = dir.absoluteFilePath(QStringLiteral("renamed.png"));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), newPath, 5000);
    QVERIFY(!stray);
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

    bool stray = false;
    dismissNextWarning(&window, &stray);   // B2-11:不合法就留在框里,不再弹警告框
    const auto rejectCase = [&](const QString& badName) {
        bool rejected = false;
        driveRejectedRename(&window, badName, &rejected);
        renameAct->trigger();
        QVERIFY2(rejected, qPrintable(badName));
        // 被拒:当前文档与盘上文件均不变。
        QCOMPARE(ctx.document()->currentPath(), pathA);
        QVERIFY(QFile::exists(pathA));
        QVERIFY(QFile::exists(pathB));
    };

    rejectCase(QStringLiteral(" "));         // 空名(trim 后为空)
    rejectCase(QStringLiteral("a?b.png"));   // 非法字符
    rejectCase(QStringLiteral("b.png"));     // 同名已存在:提示且不覆盖
    rejectCase(QStringLiteral("CON.png"));   // Windows 保留设备名(Codex 中级)
    // 结尾点(Codex 中级):扩展名固定后只会出现在无扩展名的文件上,见 FileOpDialogsTest。
    QVERIFY(!stray);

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
    bool stray = false;
    dismissNextWarning(&window, &stray);      // 防挂器:成功路径不该有警告
    driveRenameDialog(&window, QStringLiteral("kept.png"));
    renameAct->trigger();

    const QString newPath = dir.absoluteFilePath(QStringLiteral("kept.png"));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), newPath, 5000);
    QVERIFY(!stray);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("kept.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 125);   // 记忆已随重命名迁移
}

// B2-11:扩展名固定在框里,输入别的扩展名只当主干的一部分(改扩展名不会转换格式,
// 看图窗里多半是误操作;此前的「更改扩展名」确认框随之取消)。
void MainWindowFileOpsTest::renameKeepsTheExtension() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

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

    bool stray = false;
    dismissNextWarning(&window, &stray);   // 成功路径不该有警告
    driveRenameDialog(&window, QStringLiteral("a.txt"));
    renameAct->trigger();
    const QString kept = dir.absoluteFilePath(QStringLiteral("a.txt.png"));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), kept, 5000);
    QVERIFY(!stray);
    QVERIFY(!QFile::exists(pathA));
    QVERIFY(!QFile::exists(dir.absoluteFilePath(QStringLiteral("a.txt"))));
}

// Codex 中级:仅大小写调整是同一文件(Windows 常规卷),放行不当冲突。
void MainWindowFileOpsTest::renameCaseOnlySucceeds() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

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

    bool stray = false;
    dismissNextWarning(&window, &stray);      // 防挂器:成功路径不该有警告
    driveRenameDialog(&window, QStringLiteral("A.png"));
    renameAct->trigger();

    const QString newPath = dir.absoluteFilePath(QStringLiteral("A.png"));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), newPath, 5000);
    QVERIFY(!stray);
    // 盘上实名已是大写 A(entryList 返回实际存储名)。
    QVERIFY(dir.entryList(QDir::Files).contains(QStringLiteral("A.png")));
}

// Codex 低级:重命名失败恢复——源被外部句柄占用(不共享删除),短重试
// 用尽后警告并重开原图,盘面无变化。
void MainWindowFileOpsTest::renameLockedFileRecovers() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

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

#ifdef Q_OS_WIN
    // 持读句柄(Qt 打开不含 FILE_SHARE_DELETE)→ MoveFile 全程失败。
    QFile locker(pathA);
    QVERIFY(locker.open(QIODevice::ReadOnly));
#else
    const auto origDirPerms = QFileInfo(tmp.path()).permissions();
    const auto restoreDirPerms = qScopeGuard([&] { QFile::setPermissions(tmp.path(), origDirPerms); });
    QVERIFY(QFile::setPermissions(
        tmp.path(),
        origDirPerms & ~(QFileDevice::WriteOwner | QFileDevice::WriteUser
                         | QFileDevice::WriteGroup | QFileDevice::WriteOther)));
#endif

    bool sawWarning = false;
    driveRenameDialog(&window, QStringLiteral("locked.png"));
    dismissNextWarning(&window, &sawWarning);
    renameAct->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(sawWarning, 8000);   // 含 ~1s 重试期

#ifdef Q_OS_WIN
    locker.close();
#else
    QVERIFY(QFile::setPermissions(tmp.path(), origDirPerms));
#endif
    QVERIFY(QFile::exists(pathA));
    QVERIFY(!QFile::exists(dir.absoluteFilePath(QStringLiteral("locked.png"))));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), pathA, 5000);   // 已恢复显示
}

namespace {

// 冲突三选框驱动器:等 fileOpsOverwriteBox,按文本点按钮;buttonText 为空则
// close()(等效取消)。照抄 QuickSaveE2E driveBox 手法。
void driveConflictBox(QWidget* parent, const QString& buttonText) {
    startModalDriver(parent, [buttonText]() -> bool {
        QWidget* m = QApplication::activeModalWidget();
        if (!m || m->objectName() != QStringLiteral("fileOpsOverwriteBox")) return false;
        if (buttonText.isEmpty()) {
            m->close();
            return true;
        }
        const auto buttons = m->findChildren<QPushButton*>();
        for (QPushButton* b : buttons) {
            if (b->text() == buttonText) {
                b->click();
                return true;
            }
        }
        return false;
    });
}

// 经 moc 反射调 MainWindow 私有 Q_INVOKABLE(绕开原生目录选择对话框,
// 菜单槽仅负责弹目录框后转调这两个方法)。
bool invokeTransfer(janus::ui::MainWindow& window, const char* method,
                    const QString& dirPath) {
    bool ret = false;
    const bool called = QMetaObject::invokeMethod(
        &window, method, Qt::DirectConnection,
        Q_RETURN_ARG(bool, ret), Q_ARG(QString, dirPath));
    return called && ret;
}

}  // namespace

// 复制到文件夹:目标出现同名副本,源不动,看图窗仍停留在原图。
void MainWindowFileOpsTest::copyToFolderKeepsSourceAndCurrent() {
    QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
    QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
    QDir dirA(tmpA.path());
    const QString src = writeImage(dirA, QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    // 菜单动作存在且有图时启用(触发走原生目录框,此处只验证使能态)。
    QAction* copyAct = findActionByName(window, QStringLiteral("actFileCopyTo"));
    QVERIFY2(copyAct, "文件菜单缺少复制到文件夹动作(actFileCopyTo)");
    QTRY_VERIFY_WITH_TIMEOUT(copyAct->isEnabled(), 5000);

    bool stray = false;
    dismissNextWarning(&window, &stray);      // 防挂器:成功路径不该有警告
    QVERIFY(invokeTransfer(window, "copyCurrentTo", tmpB.path()));
    QVERIFY(!stray);

    const QString target = QDir(tmpB.path()).absoluteFilePath(QStringLiteral("a.png"));
    QVERIFY(QFile::exists(target));            // 副本已落盘
    QVERIFY(QFile::exists(src));               // 源不动
    QCOMPARE(ctx.document()->currentPath(), src);   // 复制后留在原图
    QCOMPARE(QImage(target).pixelColor(5, 5), QColor(30, 120, 220));
}

// 移动到文件夹:源消失,目标出现,看图窗按 A5 删除语义切到最近邻续看。
void MainWindowFileOpsTest::moveToFolderSwitchesToNeighbor() {
    QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
    QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
    QDir dirA(tmpA.path());
    const QString src   = writeImage(dirA, QStringLiteral("a.png"));
    const QString other = writeImage(dirA, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    QAction* moveAct = findActionByName(window, QStringLiteral("actFileMoveTo"));
    QVERIFY2(moveAct, "文件菜单缺少移动到文件夹动作(actFileMoveTo)");
    QTRY_VERIFY_WITH_TIMEOUT(moveAct->isEnabled(), 5000);

    // 放大一档(125%):供移动后从新位置回开时验证 P13d 记忆迁移。
    QAction* zoomInAct = nullptr;
    for (QAction* a : window.findChildren<QAction*>())
        if (a->text() == QStringLiteral("放大")) { zoomInAct = a; break; }
    QVERIFY(zoomInAct);
    zoomInAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(statusPct(window), 125, 5000);

    bool stray = false;
    dismissNextWarning(&window, &stray);      // 防挂器:成功路径不该有警告
    QVERIFY(invokeTransfer(window, "moveCurrentTo", tmpB.path()));
    QVERIFY(!stray);

    const QString target = QDir(tmpB.path()).absoluteFilePath(QStringLiteral("a.png"));
    QVERIFY(QFile::exists(target));
    QVERIFY(!QFile::exists(src));                  // 源已移走
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), other, 5000);   // 最近邻续看

    // Codex 低级:等过 watcher 防抖(200ms)再断言状态未被延迟回调打翻。
    QTest::qWait(350);
    QCOMPARE(ctx.document()->currentPath(), other);
    QCOMPARE(ctx.navigator()->currentPath(), other);

    // P13d 移动侧记忆迁移:从新位置回开,缩放还原 125%。
    window.openImage(target);
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), target, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("a.png"))
            && statusPct(window) >= 0, 5000);
    QCOMPARE(statusPct(window), 125);
}

// 冲突三选(confirmOverwrite 默认开):取消=不动;保留两者=自动让位 (1);
// 覆盖=重写目标不新增副本。复用 P10/A5 语义。
void MainWindowFileOpsTest::transferConflictThreeChoices() {
    QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
    QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
    QDir dirA(tmpA.path());
    QDir dirB(tmpB.path());
    const QString src = writeImage(dirA, QStringLiteral("a.png"));            // 蓝
    writeImage(dirB, QStringLiteral("a.png"), QColor(60, 200, 60));           // 目标预置:绿

    FakeConfig cfg;   // ui/general/confirmOverwrite 默认开
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    const QString target = dirB.absoluteFilePath(QStringLiteral("a.png"));
    const QString copy1  = dirB.absoluteFilePath(QStringLiteral("a (1).png"));

    bool stray = false;
    dismissNextWarning(&window, &stray);   // 防挂器:三选流程不该有额外警告框

    // ① 取消:目标不动,无副本。
    driveConflictBox(&window, QString());
    QVERIFY(!invokeTransfer(window, "copyCurrentTo", tmpB.path()));
    QCOMPARE(QImage(target).pixelColor(5, 5), QColor(60, 200, 60));
    QVERIFY(!QFile::exists(copy1));

    // ② 保留两者:让位 a (1).png,目标原件不动。
    driveConflictBox(&window, QStringLiteral("保留两者"));
    QVERIFY(invokeTransfer(window, "copyCurrentTo", tmpB.path()));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(copy1), 5000);
    QCOMPARE(QImage(copy1).pixelColor(5, 5), QColor(30, 120, 220));
    QCOMPARE(QImage(target).pixelColor(5, 5), QColor(60, 200, 60));

    // ③ 覆盖:目标重写为源内容,不新增 a (2).png。
    driveConflictBox(&window, QStringLiteral("覆盖"));
    QVERIFY(invokeTransfer(window, "copyCurrentTo", tmpB.path()));
    QTRY_VERIFY_WITH_TIMEOUT(
        QImage(target).pixelColor(5, 5) == QColor(30, 120, 220), 5000);
    QVERIFY(!QFile::exists(dirB.absoluteFilePath(QStringLiteral("a (2).png"))));
    QVERIFY(QFile::exists(src));   // 复制语义:源始终不动
}

// confirmOverwrite 关:不弹框,维持 P10「永不覆盖」契约自动让位。
void MainWindowFileOpsTest::transferAutoRenamesWhenConfirmOff() {
    QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
    QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
    QDir dirA(tmpA.path());
    QDir dirB(tmpB.path());
    const QString src = writeImage(dirA, QStringLiteral("a.png"));
    writeImage(dirB, QStringLiteral("a.png"), QColor(60, 200, 60));

    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/general/confirmOverwrite"), false);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    bool stray = false;
    dismissNextWarning(&window, &stray);      // 防挂器:不该出现任何模态框
    QVERIFY(invokeTransfer(window, "copyCurrentTo", tmpB.path()));   // 无模态框直接完成
    QVERIFY(!stray);

    const QString target = dirB.absoluteFilePath(QStringLiteral("a.png"));
    const QString copy1  = dirB.absoluteFilePath(QStringLiteral("a (1).png"));
    QVERIFY(QFile::exists(copy1));                                    // 自动让位
    QCOMPARE(QImage(copy1).pixelColor(5, 5), QColor(30, 120, 220));
    QCOMPARE(QImage(target).pixelColor(5, 5), QColor(60, 200, 60));   // 原件未被覆盖
    QVERIFY(QApplication::activeModalWidget() == nullptr);
}

// 守卫:目标即当前目录 → 拒绝(提示后不执行,不产生副本)。
void MainWindowFileOpsTest::transferToCurrentDirRejected() {
    QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
    QDir dirA(tmpA.path());
    const QString src = writeImage(dirA, QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    bool sawWarning = false;
    dismissNextWarning(&window, &sawWarning);
    QVERIFY(!invokeTransfer(window, "copyCurrentTo", tmpA.path()));
    QTRY_VERIFY_WITH_TIMEOUT(sawWarning, 5000);

    // 目录内除源外不得多出任何文件(无 a (1).png 之类)。
    const QStringList files =
        dirA.entryList(QDir::Files | QDir::NoDotAndDotDot);
    QCOMPARE(files.size(), 1);
    QVERIFY(QFile::exists(src));
    QCOMPARE(ctx.document()->currentPath(), src);   // 仍停留在原图
}

// Codex 低级:移动失败回滚——源被外部句柄占用(rename 失败→copy 成功→
// 删源失败→回滚删副本),不留两处,警告后恢复原图显示。
void MainWindowFileOpsTest::moveLockedSourceRollsBack() {
    QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
    QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
    QDir dirA(tmpA.path());
    QDir dirB(tmpB.path());
    const QString src = writeImage(dirA, QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

#ifdef Q_OS_WIN
    // 持读句柄(不共享删除):rename/删源全程失败,copy 读共享可成。
    QFile locker(src);
    QVERIFY(locker.open(QIODevice::ReadOnly));
#else
    const auto origDirAPerms = QFileInfo(tmpA.path()).permissions();
    const auto restoreDirAPerms = qScopeGuard([&] { QFile::setPermissions(tmpA.path(), origDirAPerms); });
    QVERIFY(QFile::setPermissions(
        tmpA.path(),
        origDirAPerms & ~(QFileDevice::WriteOwner | QFileDevice::WriteUser
                          | QFileDevice::WriteGroup | QFileDevice::WriteOther)));
#endif

    bool sawWarning = false;
    dismissNextWarning(&window, &sawWarning);
    QVERIFY(invokeTransfer(window, "moveCurrentTo", tmpB.path()));
    QTRY_VERIFY_WITH_TIMEOUT(sawWarning, 8000);

#ifdef Q_OS_WIN
    locker.close();
#else
    QVERIFY(QFile::setPermissions(tmpA.path(), origDirAPerms));
#endif
    QVERIFY(QFile::exists(src));                                        // 源仍在
    QVERIFY(dirB.entryList(QDir::Files | QDir::NoDotAndDotDot).isEmpty());   // 副本已回滚
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), src, 5000);     // 恢复显示
}

// B2-11:「复制到文件夹」打开同一个复制 / 移动对话框。最近目标在最前且已选中;
// 切到「移动」再确认按移动执行;确认后目标记进最近列表。
void MainWindowFileOpsTest::transferDialogOffersRecentTargets() {
    QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
    QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
    QDir dirA(tmpA.path());
    const QString src = writeImage(dirA, QStringLiteral("a.png"));
    const QString other = writeImage(dirA, QStringLiteral("b.png"), QColor(200, 60, 60));

    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/file/recentTargetDirs"),
            QStringList{tmpB.path(), tmpA.path()});   // 来源文件夹不该列出
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(src));
    QVERIFY(ctx.document()->open(src));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QAction* copyAct = findActionByName(window, QStringLiteral("actFileCopyTo"));
    QVERIFY(copyAct);
    QTRY_VERIFY_WITH_TIMEOUT(copyAct->isEnabled(), 5000);

    QString firstTarget;
    bool listedSource = false;
    bool stray = false;
    dismissNextWarning(&window, &stray);
    startModalDriver(&window, [&]() -> bool {
        QWidget* m = QApplication::activeModalWidget();
        if (!m || m->objectName() != QStringLiteral("transferDialog")) return false;
        auto* list = m->findChild<QListWidget*>(QStringLiteral("transferTargets"));
        auto* move = m->findChild<QPushButton*>(QStringLiteral("transferMove"));
        auto* ok = m->findChild<QPushButton*>(QStringLiteral("transferAccept"));
        if (!list || !move || !ok || !list->currentItem()) return false;
        firstTarget = list->currentItem()->data(Qt::UserRole).toString();
        for (int row = 0; row < list->count(); ++row)
            if (QDir(list->item(row)->data(Qt::UserRole).toString()) == QDir(tmpA.path()))
                listedSource = true;
        move->click();   // 从「复制」打开,切到「移动」
        ok->click();
        return true;
    });
    copyAct->trigger();

    const QString target = QDir(tmpB.path()).absoluteFilePath(QStringLiteral("a.png"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(target), 5000);
    QVERIFY(QDir(firstTarget) == QDir(tmpB.path()));
    QVERIFY(!listedSource);
    QVERIFY(!QFile::exists(src));                                    // 按移动执行
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), other, 5000);
    QVERIFY(!stray);
    const QStringList recent = cfg.get(QStringLiteral("ui/file/recentTargetDirs")).toStringList();
    QVERIFY(!recent.isEmpty() && QDir(recent.first()) == QDir(tmpB.path()));
}

// 片F4:设为壁纸子菜单接线——无文档置灰,开图启用;三样式动作齐备。
// 不触发动作本体:真实路径会改测试机桌面壁纸(注册表+SPI),纯逻辑已由
// WallpaperSetterTest 覆盖,系统调用留手测矩阵。
void MainWindowFileOpsTest::wallpaperMenuEnablesWithDocument() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* wallpaperMenu = window.findChild<QMenu*>(QStringLiteral("menuFileWallpaper"));
    QVERIFY2(wallpaperMenu, "文件菜单缺少设为壁纸子菜单(menuFileWallpaper)");
    QVERIFY(!wallpaperMenu->isEnabled());   // 未开文档:整组置灰

    QVERIFY(findActionByName(window, QStringLiteral("actFileWallpaperFill")));
    QVERIFY(findActionByName(window, QStringLiteral("actFileWallpaperCenter")));
    QVERIFY(findActionByName(window, QStringLiteral("actFileWallpaperTile")));

    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(wallpaperMenu->isEnabled(), 5000);
}

namespace {

// 片F4a:触发菜单文案匹配的动作(旋转/壁纸样式经文案定位,避免暴露私有)。
QAction* actionByText(janus::ui::MainWindow& window, const QString& text) {
    for (QAction* a : window.findChildren<QAction*>())
        if (a->text() == text) return a;
    return nullptr;
}

// 片F4a:读 AppData/wallpaper 下最新落盘产物尺寸(dryRun 也真实落盘)。
QSize latestWallpaperSize() {
    const QString dirPath =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
        + QStringLiteral("/wallpaper");
    QDir dir(dirPath);
    const auto files = dir.entryList({QStringLiteral("wallpaper_*.png")},
                                     QDir::Files, QDir::Time);
    return files.isEmpty() ? QSize() : QImage(dir.absoluteFilePath(files.first())).size();
}

}  // namespace

// 片F4a(Codex 中级修正回归):旋转后设壁纸取 orientedImage——160×120 图
// 向右旋转 90° 后,落盘产物应为 120×160(旋转前会是 160×120,即用了未应用
// 朝向的 currentSourceImage 的 bug 现场)。dryRun 缝跳过真实系统调用。
void MainWindowFileOpsTest::wallpaperDryRunUsesOrientedFrame() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));   // 160×120

    FakeConfig cfg;
    cfg.values.insert(QStringLiteral("ui/wallpaper/dryRun"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    QAction* rotate = actionByText(window, QStringLiteral("向右旋转 90°"));
    QVERIFY2(rotate, "缺少向右旋转动作");
    rotate->trigger();

    QAction* fill = findActionByName(window, QStringLiteral("actFileWallpaperFill"));
    QVERIFY(fill);
    QTRY_VERIFY_WITH_TIMEOUT(fill->isEnabled(), 5000);
    fill->trigger();

    QTRY_COMPARE_WITH_TIMEOUT(latestWallpaperSize(), QSize(120, 160), 5000);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("填充")));
}

// 片F4a(Codex 低级修正):三样式动作各自绑定到对应 WallpaperStyle——
// dryRun 触发后状态栏文案区分填充/居中/平铺,防日后调数组顺序静默接错。
void MainWindowFileOpsTest::wallpaperDryRunBindsEachStyle() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString pathA = writeImage(dir, QStringLiteral("a.png"));

    FakeConfig cfg;
    cfg.values.insert(QStringLiteral("ui/wallpaper/dryRun"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QVERIFY(ctx.navigator()->setCurrent(pathA));
    QVERIFY(ctx.document()->open(pathA));
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

    const struct { const char* obj; QString word; } cases[] = {
        {"actFileWallpaperFill",   QStringLiteral("填充")},
        {"actFileWallpaperCenter", QStringLiteral("居中")},
        {"actFileWallpaperTile",   QStringLiteral("平铺")},
    };
    for (const auto& c : cases) {
        QAction* act = findActionByName(window, QString::fromLatin1(c.obj));
        QVERIFY2(act, c.obj);
        QTRY_VERIFY_WITH_TIMEOUT(act->isEnabled(), 5000);
        act->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(
            window.statusBar()->currentMessage().contains(c.word), 5000);
    }
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MainWindowFileOps) {
    QApplication app(argc, argv);
    // 片F4a:隔离 AppDataLocation 到测试目录,壁纸产物不落用户真实数据目录。
    QStandardPaths::setTestModeEnabled(true);
    MainWindowFileOpsTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "MainWindowFileOpsTest.moc"
