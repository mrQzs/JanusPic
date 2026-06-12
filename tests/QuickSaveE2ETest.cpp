// P10 端到端：MainWindow "快速另存为" 子菜单 — 免对话框、同目录冲突让位、
// 自定义输出目录（配置驱动）、无文档时禁用。offscreen QApplication 自动化。

#include "janus/ui/MainWindow.h"

#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QMenu>
#include <QSettings>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, int w, int h, QColor c) {
    QImage im(w, h, QImage::Format_RGB32);
    im.fill(c);
    const QString p = dir.absoluteFilePath(name);
    if (!im.save(p, "PNG")) qFatal("failed to write test image: %s", qPrintable(p));
    return p;
}

void resetTestSettings(const QString& application) {
    QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                       QStringLiteral("JanusPicTest"), application);
    settings.clear();
    settings.sync();
}

QMenu* findQuickSaveMenu(QWidget* root) {
    const auto menus = root->findChildren<QMenu*>();
    for (QMenu* m : menus) {
        if (m->title().contains(QStringLiteral("快速另存为"))) return m;
    }
    return nullptr;
}

QAction* findFormatAction(QMenu* menu, const QString& text) {
    if (!menu) return nullptr;
    const auto acts = menu->actions();
    for (QAction* a : acts) {
        if (a->text() == text) return a;
    }
    return nullptr;
}

}  // namespace

class QuickSaveE2ETest : public QObject {
    Q_OBJECT
private slots:
    void menuDisabledUntilDocumentOpen();
    void savesPngNextToOriginalWithConflictSuffix();
    void savesJpgWithExtension();
    void customOutputDirFromConfig();
};

void QuickSaveE2ETest::menuDisabledUntilDocumentOpen() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeImage(dir, QStringLiteral("img.png"), 64, 48, QColor(10, 200, 30));

    resetTestSettings(QStringLiteral("QuickSaveEnable"));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("QuickSaveEnable"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QMenu* qs = findQuickSaveMenu(&window);
    QVERIFY2(qs, "未找到“快速另存为”子菜单");
    QVERIFY(!qs->menuAction()->isEnabled());

    ctx.navigator()->setCurrent(p);
    QVERIFY(ctx.document()->open(p));
    QTRY_VERIFY_WITH_TIMEOUT(qs->menuAction()->isEnabled(), 5000);
}

void QuickSaveE2ETest::savesPngNextToOriginalWithConflictSuffix() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeImage(dir, QStringLiteral("img.png"), 64, 48, QColor(200, 60, 20));

    resetTestSettings(QStringLiteral("QuickSavePng"));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("QuickSavePng"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    ctx.navigator()->setCurrent(p);
    QVERIFY(ctx.document()->open(p));
    QMenu* qs = findQuickSaveMenu(&window);
    QVERIFY(qs);
    QTRY_VERIFY_WITH_TIMEOUT(qs->menuAction()->isEnabled(), 5000);

    QAction* png = findFormatAction(qs, QStringLiteral("PNG"));
    QVERIFY2(png, "快速另存为子菜单缺少 PNG 项");
    png->trigger();

    // img.png 已存在 → 让位为 img (1).png，且内容与原图一致（PNG 无损）
    const QString expect = dir.absoluteFilePath(QStringLiteral("img (1).png"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(expect), 5000);
    const QImage back(expect);
    QCOMPARE(back.size(), QSize(64, 48));
    QCOMPARE(back.pixelColor(5, 5), QColor(200, 60, 20));
}

void QuickSaveE2ETest::savesJpgWithExtension() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeImage(dir, QStringLiteral("img.png"), 64, 48, QColor(60, 90, 160));

    resetTestSettings(QStringLiteral("QuickSaveJpg"));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("QuickSaveJpg"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    ctx.navigator()->setCurrent(p);
    QVERIFY(ctx.document()->open(p));
    QMenu* qs = findQuickSaveMenu(&window);
    QVERIFY(qs);
    QTRY_VERIFY_WITH_TIMEOUT(qs->menuAction()->isEnabled(), 5000);

    QAction* jpg = findFormatAction(qs, QStringLiteral("JPG"));
    QVERIFY2(jpg, "快速另存为子菜单缺少 JPG 项");
    jpg->trigger();

    const QString expect = dir.absoluteFilePath(QStringLiteral("img.jpg"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(expect), 5000);
    QCOMPARE(QImage(expect).size(), QSize(64, 48));
}

void QuickSaveE2ETest::customOutputDirFromConfig() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QTemporaryDir out; QVERIFY(out.isValid());
    QDir dir(tmp.path());
    const QString p = writeImage(dir, QStringLiteral("img.png"), 64, 48, QColor(120, 40, 220));

    resetTestSettings(QStringLiteral("QuickSaveCustomDir"));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("QuickSaveCustomDir"));
    cfg.set(QStringLiteral("ui/quickSaveDirMode"), QStringLiteral("custom"));
    cfg.set(QStringLiteral("ui/quickSaveDirPath"), out.path());
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    ctx.navigator()->setCurrent(p);
    QVERIFY(ctx.document()->open(p));
    QMenu* qs = findQuickSaveMenu(&window);
    QVERIFY(qs);
    QTRY_VERIFY_WITH_TIMEOUT(qs->menuAction()->isEnabled(), 5000);

    QAction* webp = findFormatAction(qs, QStringLiteral("WebP"));
    QVERIFY2(webp, "快速另存为子菜单缺少 WebP 项");
    webp->trigger();

    const QString expect = QDir(out.path()).absoluteFilePath(QStringLiteral("img.webp"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(expect), 5000);
    QCOMPARE(QImage(expect).size(), QSize(64, 48));
}

QTEST_MAIN(QuickSaveE2ETest)
#include "QuickSaveE2ETest.moc"
