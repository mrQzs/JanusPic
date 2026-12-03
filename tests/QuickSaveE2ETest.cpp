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
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, int w, int h, QColor c) {
    QImage im(w, h, QImage::Format_RGB32);
    im.fill(c);
    const QString p = dir.absoluteFilePath(name);
    if (!im.save(p, "PNG")) qFatal("failed to write test image: %s", qPrintable(p));
    return p;
}

QString writeTransparentImage(const QDir& dir, const QString& name) {
    QImage image(64, 48, QImage::Format_ARGB32);
    image.fill(QColor(20, 40, 60, 0));
    for (int y = 12; y < 36; ++y)
        for (int x = 16; x < 48; ++x)
            image.setPixelColor(x, y, QColor(220, 40, 30, 255));
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG"))
        qFatal("failed to write transparent test image: %s", qPrintable(path));
    return path;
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
    // B4-07:格式行是「PNG · 无损」「JPG · 质量 92」这类,按前缀找。
    for (QAction* a : acts) {
        if (a->text() == text || a->text().startsWith(text + QStringLiteral(" · "))) return a;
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
    void transparentJpgQuickSaveFallsBackToPng();
    void customOutputDirFromConfig();
    void overwriteConfirmOffersThreeChoices();   // A5:覆盖/保留两者/取消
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
    // A5 覆盖前确认关闭:本用例锁定 P10「静默让位」契约;确认框走独立用例。
    cfg.set(QStringLiteral("ui/general/confirmOverwrite"), false);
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

void QuickSaveE2ETest::transparentJpgQuickSaveFallsBackToPng() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = writeTransparentImage(
        dir, QStringLiteral("cutout.png"));

    resetTestSettings(QStringLiteral("QuickSaveTransparent"));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("QuickSaveTransparent"));
    // The source PNG already occupies the preferred safe path; keep quick-save
    // dialog-free and verify that normal conflict numbering still applies.
    cfg.set(QStringLiteral("ui/general/confirmOverwrite"), false);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    ctx.navigator()->setCurrent(path);
    QVERIFY(ctx.document()->open(path));
    QMenu* quickSave = findQuickSaveMenu(&window);
    QVERIFY(quickSave);
    QTRY_VERIFY_WITH_TIMEOUT(quickSave->menuAction()->isEnabled(), 5000);
    QAction* jpg = findFormatAction(quickSave, QStringLiteral("JPG"));
    QVERIFY(jpg);
    jpg->trigger();

    const QString expected =
        dir.absoluteFilePath(QStringLiteral("cutout (1).png"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(expected), 5000);
    QVERIFY(!QFile::exists(
        dir.absoluteFilePath(QStringLiteral("cutout.jpg"))));
    const QImage roundTrip(expected);
    QVERIFY(!roundTrip.isNull());
    QCOMPARE(roundTrip.pixelColor(0, 0).alpha(), 0);
    QVERIFY(window.statusBar()->currentMessage().contains(QStringLiteral("PNG")));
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

// A5 覆盖前确认(默认开):目标同名已存在时弹三选框。依次驱动
// 「保留两者」(生成 (1) 副本)与「覆盖」(重写目标,不再新增副本)。
void QuickSaveE2ETest::overwriteConfirmOffersThreeChoices() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeImage(dir, QStringLiteral("img.png"), 64, 48,
                                 QColor(10, 200, 90));

    resetTestSettings(QStringLiteral("QuickSaveOverwrite"));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("QuickSaveOverwrite"));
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
    QVERIFY(png);

    // 弹框驱动器:等 quickSaveOverwriteBox 出现,按文本点按钮。
    const auto driveBox = [&window](const QString& buttonText) {
        auto* driver = new QTimer(&window);
        driver->setInterval(50);
        QObject::connect(driver, &QTimer::timeout, driver,
                         [driver, buttonText] {
            QWidget* m = QApplication::activeModalWidget();
            if (!m || m->objectName() != QStringLiteral("quickSaveOverwriteBox"))
                return;
            const auto buttons = m->findChildren<QPushButton*>();
            for (QPushButton* b : buttons) {
                if (b->text() == buttonText) {
                    b->click();
                    driver->stop();
                    driver->deleteLater();
                    return;
                }
            }
        });
        driver->start();
    };

    // 第一次:img.png(源自身)已存在 → 选「保留两者」→ 让位 img (1).png。
    driveBox(QStringLiteral("保留两者"));
    png->trigger();
    const QString copy1 = dir.absoluteFilePath(QStringLiteral("img (1).png"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(copy1), 5000);

    // 第二次:选「覆盖」→ 重写 img.png,不得出现 img (2).png。
    driveBox(QStringLiteral("覆盖"));
    png->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(QApplication::activeModalWidget() == nullptr, 5000);
    QVERIFY(!QFile::exists(dir.absoluteFilePath(QStringLiteral("img (2).png"))));
    QCOMPARE(QImage(p).pixelColor(5, 5), QColor(10, 200, 90));   // 覆盖后内容仍为当前图
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(QuickSaveE2E, QuickSaveE2ETest)
#include "QuickSaveE2ETest.moc"
