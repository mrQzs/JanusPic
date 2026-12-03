// A5 删除管线端到端(永久删除路径;回收站分支仅调用不同,不在自动化
// 测试中触碰真实回收站):删除后导航跳最近邻续看;删除最后一张回到
// 欢迎屏;无文档时菜单项禁用。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>

#ifdef Q_OS_WIN
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <thread>
#endif

using namespace janus;

namespace {

QString writePng(const QDir& dir, const QString& name) {
    QImage img(32, 24, QImage::Format_RGB32);
    img.fill(Qt::darkYellow);
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("failed to write test image: %s", qPrintable(p));
    return p;
}

QAction* findDeleteAction(QWidget* root) {
    // 按「删除」文本 + Delete 快捷键双条件匹配,避开其他含"删除"的项。
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* menu : menus)
        for (QAction* a : menu->actions())
            if (a->shortcut() == QKeySequence(QKeySequence::Delete)
                && a->text().contains(QStringLiteral("删除"))) return a;
    return nullptr;
}

// B2-11:删除先弹确认对话框(永久删除一律确认)。在嵌套事件循环里找到它并按键;
// 没弹出也不常驻(10 秒兜底自毁)。
void answerDeleteConfirm(bool accept) {
    auto* poll = new QTimer(qApp);
    poll->setInterval(10);
    QObject::connect(poll, &QTimer::timeout, poll, [poll, accept] {
        QWidget* dialog = QApplication::activeModalWidget();
        if (!dialog || dialog->objectName() != QLatin1String("fileDeleteDialog")) return;
        if (auto* button = dialog->findChild<QPushButton*>(
                accept ? QStringLiteral("confirmAccept") : QStringLiteral("confirmCancel")))
            button->click();
        poll->deleteLater();
    });
    poll->start();
    QTimer::singleShot(10000, poll, &QObject::deleteLater);
}

void resetTestSettings(const QString& application) {
    QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                       QStringLiteral("JanusPicTest"), application);
    settings.clear();
    settings.sync();
}

}  // namespace

class DeletePipelineE2ETest : public QObject {
    Q_OBJECT
private slots:
    void deleteDisabledWithoutDocument() {
        resetTestSettings(QStringLiteral("DeleteDisabled"));
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("DeleteDisabled"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QAction* del = findDeleteAction(&window);
        QVERIFY(del);
        QVERIFY(!del->isEnabled());   // 无文档:禁用
    }

    void permanentDeleteAdvancesToNeighbor() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString a = writePng(dir, QStringLiteral("a.png"));
        const QString b = writePng(dir, QStringLiteral("b.png"));
        const QString c = writePng(dir, QStringLiteral("c.png"));

        resetTestSettings(QStringLiteral("DeleteAdvance"));
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("DeleteAdvance"));
        cfg.set(QStringLiteral("ui/general/deleteMode"),
                QStringLiteral("permanent"));   // 不触碰真实回收站
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow window(&ctx);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // 名称升序打开中间张 b.png。
        ctx.navigator()->setSortMode(QStringLiteral("name"), false);
        QVERIFY(ctx.navigator()->setCurrent(b));
        QVERIFY(ctx.document()->open(b));
        QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

        QAction* del = findDeleteAction(&window);
        QVERIFY(del);
        QTRY_VERIFY_WITH_TIMEOUT(del->isEnabled(), 5000);
        answerDeleteConfirm(true);
        del->trigger();

        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(b), 5000);   // 真删了
        // 导航跳最近邻(refresh 契约:原位取后继 → c.png)并已打开。
        QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), c, 5000);
        // T9.2:续看 openPath(c) 会再发起后台扫描(seed 单条窗口),等
        // 完成后断言全量计数。
        QTRY_COMPARE_WITH_TIMEOUT(ctx.navigator()->count(), 2, 5000);
        QVERIFY(QFile::exists(a));
        QVERIFY(QFile::exists(c));
    }

    void deletingLastImageClosesToWelcome() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString only = writePng(dir, QStringLiteral("only.png"));

        resetTestSettings(QStringLiteral("DeleteLast"));
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("DeleteLast"));
        cfg.set(QStringLiteral("ui/general/deleteMode"),
                QStringLiteral("permanent"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow window(&ctx);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(ctx.navigator()->setCurrent(only));
        QVERIFY(ctx.document()->open(only));
        QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

        QAction* del = findDeleteAction(&window);
        QVERIFY(del);
        QTRY_VERIFY_WITH_TIMEOUT(del->isEnabled(), 5000);
        answerDeleteConfirm(true);
        del->trigger();

        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(only), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->isOpen(), 5000);   // 欢迎屏
        QTRY_VERIFY_WITH_TIMEOUT(!del->isEnabled(), 5000);           // 随关闭禁用
    }

    // B2-11:永久删除一律确认;取消后文件与当前文档原样不动。
    void cancellingPermanentDeleteKeepsFile() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString keep = writePng(dir, QStringLiteral("keep.png"));

        resetTestSettings(QStringLiteral("DeleteCancel"));
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("DeleteCancel"));
        cfg.set(QStringLiteral("ui/general/deleteMode"),
                QStringLiteral("permanent"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow window(&ctx);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QVERIFY(ctx.navigator()->setCurrent(keep));
        QVERIFY(ctx.document()->open(keep));
        QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

        QAction* del = findDeleteAction(&window);
        QVERIFY(del);
        QTRY_VERIFY_WITH_TIMEOUT(del->isEnabled(), 5000);
        answerDeleteConfirm(false);
        del->trigger();
        QVERIFY(QFile::exists(keep));
        QVERIFY(ctx.document()->isOpen());
        QCOMPARE(ctx.document()->currentPath(), keep);
    }

#ifdef Q_OS_WIN
    // 缺陷回归:缩略图后台解码/防病毒以无 FILE_SHARE_DELETE 的读句柄
    // 短暂占用文件时,删除首次失败曾直接弹「删除失败」模态框(无人值守
    // 测试环境即 300s 看门狗击杀——本轮全量测试间歇挂死的根因)。
    // 期望:有限重试等句柄释放,窗口内成功,不弹框。
    void permanentDeleteRetriesWhileHandleHeld() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString a = writePng(dir, QStringLiteral("a.png"));
        const QString b = writePng(dir, QStringLiteral("b.png"));

        resetTestSettings(QStringLiteral("DeleteRetry"));
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("DeleteRetry"));
        cfg.set(QStringLiteral("ui/general/deleteMode"),
                QStringLiteral("permanent"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow window(&ctx);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        ctx.navigator()->setSortMode(QStringLiteral("name"), false);
        QVERIFY(ctx.navigator()->setCurrent(b));
        QVERIFY(ctx.document()->open(b));
        QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->currentImage().isNull(), 5000);

        // 模拟短暂占用:原生读句柄(故意不含 FILE_SHARE_DELETE),
        // 后台线程 300ms 后释放——落在重试窗口(约 1s)之内。
        HANDLE h = CreateFileW(
            reinterpret_cast<const wchar_t*>(b.utf16()), GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        QVERIFY(h != INVALID_HANDLE_VALUE);
        // jthread:析构自动 join——QVERIFY 失败早退不再触发 std::terminate,
        // 且句柄总在线程内关闭,无泄漏(Codex 中级项)。
        std::jthread releaser([h]() {
            ::Sleep(300);
            ::CloseHandle(h);
        });

        QAction* del = findDeleteAction(&window);
        QVERIFY(del);
        QTRY_VERIFY_WITH_TIMEOUT(del->isEnabled(), 5000);
        answerDeleteConfirm(true);
        del->trigger();   // 首次 remove 失败 → 重试至句柄释放

        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(b), 5000);   // 重试后删成
        QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), a, 5000);
        QVERIFY(!QApplication::activeModalWidget());          // 未弹「删除失败」
    }
#endif
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(DeletePipelineE2E, DeletePipelineE2ETest)
#include "DeletePipelineE2ETest.moc"
