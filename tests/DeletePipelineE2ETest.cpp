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
#include <QSettings>
#include <QTemporaryDir>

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
        del->trigger();

        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(b), 5000);   // 真删了
        // 导航跳最近邻(refresh 契约:原位取后继 → c.png)并已打开。
        QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), c, 5000);
        QCOMPARE(ctx.navigator()->count(), 2);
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
        del->trigger();

        QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(only), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->isOpen(), 5000);   // 欢迎屏
        QTRY_VERIFY_WITH_TIMEOUT(!del->isEnabled(), 5000);           // 随关闭禁用
    }
};

QTEST_MAIN(DeletePipelineE2ETest)
#include "DeletePipelineE2ETest.moc"
