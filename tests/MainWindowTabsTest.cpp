#include "janus/ui/MainWindow.h"
#include <QHash>
#include "janus/uikit/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/ServiceLocator.h"
#include "ImageView.h"

#include <QAbstractScrollArea>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QDropEvent>
#include <QFile>
#include <QImage>
#include <QLineEdit>
#include <QMimeData>
#include <QPushButton>
#include <QTabBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolBar>
#include <QUrl>
#include <QtTest>

using namespace janus;

namespace {

QString writeSolidImage(const QDir& dir, const QString& name, QColor color,
                        QSize size = QSize(240, 180)) {
    QImage img(size, QImage::Format_RGB32);
    img.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to save test image: %s", qPrintable(path));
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

}  // namespace

class MainWindowTabsTest : public QObject {
    Q_OBJECT
private slots:
    void tabBarAutoHidesOnSingleTabAndShowsOnMultipleTabs();
    void openInNewTabDeduplicatesExistingPathAndReusesBlankTab();
    void viewStateZoomAndRotationIsolatedPerTab();
    void directoryFilterIsolatedPerTab();
    void editHistoryAndUndoRedoIsolatedPerTab();
    void closingDirtyBackgroundTabPromptsAndRespectsCancelOrDiscard();
    void multiFileDropOpensMultipleTabs();
    void fullscreenHidesAndRestoresMultiTabBar();
    void persistsAndRestoresMultiTabSessionSkippingMissingFiles();
    void enforcesMaxTabLimitWithoutCrash();
    void tabActionsNavigateCloseOthersAndDisableOnSingleBlank();
    void closingWindowWithDirtyBackgroundTabCanBeCanceled();
};

void MainWindowTabsTest::tabBarAutoHidesOnSingleTabAndShowsOnMultipleTabs() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("a.png"), Qt::red);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("b.png"), Qt::green);

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // Single tab: tab toolbar stays hidden and centralWidget stays ImageView.
    QCOMPARE(window.tabCountForTest(), 1);
    QVERIFY(!window.tabBarVisibleForTest());
    QVERIFY(qobject_cast<ui::ImageView*>(window.centralWidget()) != nullptr);

    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QCOMPARE(window.tabCountForTest(), 1);
    QVERIFY(!window.tabBarVisibleForTest());

    // Second tab: tab bar becomes visible with 2 tabs.
    window.openImageInNewTab(b);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    QCOMPARE(window.tabCountForTest(), 2);
    QCOMPARE(window.activeTabIndexForTest(), 1);
    QVERIFY(window.tabBarVisibleForTest());

    // Closing the second tab returns to single-tab mode and hides tab bar again.
    QVERIFY(window.closeTabForTest(1));
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QCOMPARE(window.tabCountForTest(), 1);
    QCOMPARE(window.activeTabIndexForTest(), 0);
    QVERIFY(!window.tabBarVisibleForTest());
}

void MainWindowTabsTest::openInNewTabDeduplicatesExistingPathAndReusesBlankTab() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("first.png"), Qt::cyan);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("second.png"), Qt::magenta);

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // Active tab is blank -> openImageInNewTab reuses it instead of leaving an empty tab.
    window.openImageInNewTab(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QCOMPARE(window.tabCountForTest(), 1);

    window.openImageInNewTab(b);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    QCOMPARE(window.tabCountForTest(), 2);
    QCOMPARE(window.activeTabIndexForTest(), 1);

    // Opening 'a' again switches back to existing tab 0 without creating a 3rd tab.
    window.openImageInNewTab(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QCOMPARE(window.tabCountForTest(), 2);
    QCOMPARE(window.activeTabIndexForTest(), 0);
}

void MainWindowTabsTest::viewStateZoomAndRotationIsolatedPerTab() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("tab_a.png"), Qt::red);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("tab_b.png"), Qt::blue);

    FakeConfig cfg;
    cfg.set(QStringLiteral("ui/viewer/perImageView"), false); // Verify tab state works independently
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = qobject_cast<ui::ImageView*>(window.centralWidget());
    QVERIFY(view);

    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    view->setOrientation(90, true, false);
    view->setZoom(2.25);

    window.openImageInNewTab(b);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    view->setOrientation(180, false, true);
    view->setZoom(0.75);

    // Switch back to tab 0 -> restores 90° + flipH + 2.25x.
    window.activateTabForTest(0);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QCOMPARE(view->rotation(), 90);
    QVERIFY(view->flippedH());
    QVERIFY(!view->flippedV());
    QVERIFY(qAbs(view->zoom() - 2.25) < 0.02);

    // Switch back to tab 1 -> restores 180° + flipV + 0.75x.
    window.activateTabForTest(1);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    QCOMPARE(view->rotation(), 180);
    QVERIFY(!view->flippedH());
    QVERIFY(view->flippedV());
    QVERIFY(qAbs(view->zoom() - 0.75) < 0.02);
}

void MainWindowTabsTest::directoryFilterIsolatedPerTab() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir root(tmp.path());
    QVERIFY(root.mkdir(QStringLiteral("dir1")));
    QVERIFY(root.mkdir(QStringLiteral("dir2")));
    const QDir d1(root.filePath(QStringLiteral("dir1")));
    const QDir d2(root.filePath(QStringLiteral("dir2")));

    const QString a1 = writeSolidImage(d1, QStringLiteral("alpha_1.png"), Qt::red);
    writeSolidImage(d1, QStringLiteral("beta_1.png"), Qt::yellow);
    const QString c1 = writeSolidImage(d2, QStringLiteral("gamma_1.png"), Qt::blue);
    writeSolidImage(d2, QStringLiteral("delta_1.png"), Qt::green);

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openImage(a1);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a1, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.navigator()->isScanning(), 3000);
    ctx.navigator()->setNameFilter(QStringLiteral("alpha"));
    QCOMPARE(ctx.navigator()->nameFilter(), QStringLiteral("alpha"));

    window.openImageInNewTab(c1);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), c1, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.navigator()->isScanning(), 3000);
    QVERIFY(ctx.navigator()->nameFilter().isEmpty());
    QCOMPARE(ctx.navigator()->count(), 2);

    // Switching back to tab 0 restores its filter ("alpha").
    window.activateTabForTest(0);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a1, 3000);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.navigator()->isScanning(), 3000);
    QCOMPARE(ctx.navigator()->nameFilter(), QStringLiteral("alpha"));
    QCOMPARE(ctx.navigator()->count(), 1);
}

void MainWindowTabsTest::editHistoryAndUndoRedoIsolatedPerTab() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("edit_a.png"), QColor(200, 20, 20));
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("view_b.png"), QColor(20, 200, 20));

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = qobject_cast<ui::ImageView*>(window.centralWidget());
    auto* editSvc = ctx.services()->get<uikit::IImageEditUiService>();
    auto* undoAct = window.findChild<QAction*>(QStringLiteral("actEditUndo"));
    auto* redoAct = window.findChild<QAction*>(QStringLiteral("actEditRedo"));
    QVERIFY(view && editSvc && undoAct && redoAct);

    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);

    // Apply pixel edit on Tab 0.
    QImage modified(240, 180, QImage::Format_RGB32);
    modified.fill(QColor(20, 20, 220));
    QVERIFY(editSvc->applyImage(modified));
    QVERIFY(undoAct->isEnabled());
    QVERIFY(window.tabDirtyForTest(0));
    QVERIFY(window.tabTitleForTest(0).startsWith(QStringLiteral("● ")));

    // Switch to Tab 1 without triggering a save prompt; Tab 1 has clean undo state.
    window.openImageInNewTab(b);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    QVERIFY(!undoAct->isEnabled());
    QVERIFY(!window.tabDirtyForTest(1));
    QVERIFY(window.tabDirtyForTest(0)); // Tab 0 keeps dirty indicator while backgrounded
    QCOMPARE(view->currentSourceImage().pixelColor(10, 10), QColor(20, 200, 20));

    // Switch back to Tab 0 -> edited blue pixels & full undo/redo stack are preserved!
    window.activateTabForTest(0);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QCOMPARE(view->currentSourceImage().pixelColor(10, 10), QColor(20, 20, 220));
    QVERIFY(undoAct->isEnabled());

    // Undo restores the original red image and clears dirty state.
    undoAct->trigger();
    QCOMPARE(view->currentSourceImage().pixelColor(10, 10), QColor(200, 20, 20));
    QVERIFY(!window.tabDirtyForTest(0));
    QVERIFY(redoAct->isEnabled());
}

void MainWindowTabsTest::closingDirtyBackgroundTabPromptsAndRespectsCancelOrDiscard() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("dirty_a.png"), Qt::red);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("clean_b.png"), Qt::green);

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* editSvc = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(editSvc);

    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QImage modified(240, 180, QImage::Format_RGB32);
    modified.fill(Qt::yellow);
    QVERIFY(editSvc->applyImage(modified));

    window.openImageInNewTab(b);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    QCOMPARE(window.activeTabIndexForTest(), 1);
    QVERIFY(window.tabDirtyForTest(0));

    // 1) Closing dirty background tab and clicking Cancel preserves the tab.
    QTimer::singleShot(40, &window, [&window] {
        auto* box = window.findChild<QDialog*>(QStringLiteral("unsavedTabEditsBox"));
        QVERIFY(box);
        auto* cancelBtn = box->findChild<QPushButton*>(QStringLiteral("cancelTabClose"));
        QVERIFY(cancelBtn);
        cancelBtn->click();
    });
    QVERIFY(!window.closeTabForTest(0));
    QCOMPARE(window.tabCountForTest(), 2);
    QVERIFY(window.tabDirtyForTest(0));

    // 2) Closing dirty background tab and clicking Discard removes the tab.
    QTimer::singleShot(40, &window, [&window] {
        auto* box = window.findChild<QDialog*>(QStringLiteral("unsavedTabEditsBox"));
        QVERIFY(box);
        auto* discardBtn = box->findChild<QPushButton*>(QStringLiteral("discardTabEdits"));
        QVERIFY(discardBtn);
        discardBtn->click();
    });
    QVERIFY(window.closeTabForTest(0));
    QCOMPARE(window.tabCountForTest(), 1);
    QCOMPARE(window.activeTabIndexForTest(), 0);
}

void MainWindowTabsTest::multiFileDropOpensMultipleTabs() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("drop1.png"), Qt::red);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("drop2.png"), Qt::green);
    const QString c = writeSolidImage(QDir(tmp.path()), QStringLiteral("drop3.png"), Qt::blue);

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(a), QUrl::fromLocalFile(b), QUrl::fromLocalFile(c)});
    const QPoint center = window.rect().center();
    QDragEnterEvent enterEv(center, Qt::CopyAction, &mime,
                            Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &enterEv);
    QVERIFY(enterEv.isAccepted());
    QDropEvent dropEv(center, Qt::CopyAction, &mime,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &dropEv);

    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), c, 3000);
    QCOMPARE(window.tabCountForTest(), 3);
    QCOMPARE(window.activeTabIndexForTest(), 2);
    QCOMPARE(window.tabTitleForTest(0), QStringLiteral("drop1.png"));
    QCOMPARE(window.tabTitleForTest(1), QStringLiteral("drop2.png"));
    QCOMPARE(window.tabTitleForTest(2), QStringLiteral("drop3.png"));
    QVERIFY(window.tabBarVisibleForTest());
}

void MainWindowTabsTest::fullscreenHidesAndRestoresMultiTabBar() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("fs1.png"), Qt::red);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("fs2.png"), Qt::blue);

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    window.openImageInNewTab(b);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    QVERIFY(window.tabBarVisibleForTest());

    QVERIFY(QMetaObject::invokeMethod(&window, "onActionFullScreen", Qt::DirectConnection));
    QVERIFY(window.isFullScreen());
    QVERIFY(!window.tabBarVisibleForTest());

    QVERIFY(QMetaObject::invokeMethod(&window, "onActionFullScreen", Qt::DirectConnection));
    QVERIFY(!window.isFullScreen());
    QVERIFY(window.tabBarVisibleForTest());
}

void MainWindowTabsTest::persistsAndRestoresMultiTabSessionSkippingMissingFiles() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("sess1.png"), Qt::red);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("sess2.png"), Qt::green);
    const QString c = writeSolidImage(QDir(tmp.path()), QStringLiteral("sess3.png"), Qt::blue);

    FakeConfig cfg;
    {
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);
        window.resize(900, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto* view = qobject_cast<ui::ImageView*>(window.centralWidget());
        QVERIFY(view);

        window.openImage(a);
        QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
        view->setOrientation(90, false, false);
        view->setZoom(1.5);

        window.openImageInNewTab(b);
        QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);

        window.openImageInNewTab(c);
        QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), c, 3000);
        view->setOrientation(270, false, false);
        view->setZoom(2.0);

        window.close();
    }

    QVERIFY(cfg.values.contains(QStringLiteral("session/openTabs")));
    // Delete the middle file to verify missing entries are pruned gracefully on restore.
    QVERIFY(QFile::remove(b));

    {
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow restored(&ctx);
        restored.show();
        QVERIFY(QTest::qWaitForWindowExposed(&restored));

        QTRY_COMPARE_WITH_TIMEOUT(restored.tabCountForTest(), 2, 3000);
        QCOMPARE(restored.activeTabIndexForTest(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(restored.shownPathForTest(), c, 3000);
        QVERIFY(restored.tabBarVisibleForTest());

        auto* view = qobject_cast<ui::ImageView*>(restored.centralWidget());
        QVERIFY(view);
        QCOMPARE(view->rotation(), 270);
        QVERIFY(qAbs(view->zoom() - 2.0) < 0.02);

        // Switching to the lazily restored background tab restores its persisted view state too.
        restored.activateTabForTest(0);
        QTRY_COMPARE_WITH_TIMEOUT(restored.shownPathForTest(), a, 3000);
        QCOMPARE(view->rotation(), 90);
        QVERIFY(qAbs(view->zoom() - 1.5) < 0.02);
    }
}

void MainWindowTabsTest::enforcesMaxTabLimitWithoutCrash() {
    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* newTabAct = window.findChild<QAction*>(QStringLiteral("actTabNew"));
    QVERIFY(newTabAct);
    for (int i = 0; i < 40; ++i) newTabAct->trigger();
    QCOMPARE(window.tabCountForTest(), 32);
    QVERIFY(window.tabBarVisibleForTest());
}

void MainWindowTabsTest::tabActionsNavigateCloseOthersAndDisableOnSingleBlank() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("nav1.png"), Qt::red);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("nav2.png"), Qt::green);
    const QString c = writeSolidImage(QDir(tmp.path()), QStringLiteral("nav3.png"), Qt::blue);

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* closeAct = window.findChild<QAction*>(QStringLiteral("actTabClose"));
    auto* closeOthersAct = window.findChild<QAction*>(QStringLiteral("actTabCloseOthers"));
    auto* nextAct = window.findChild<QAction*>(QStringLiteral("actTabNext"));
    auto* prevAct = window.findChild<QAction*>(QStringLiteral("actTabPrev"));
    QVERIFY(closeAct && closeOthersAct && nextAct && prevAct);

    // Single blank tab: close/next/prev/closeOthers all disabled.
    QVERIFY(!closeAct->isEnabled());
    QVERIFY(!closeOthersAct->isEnabled());
    QVERIFY(!nextAct->isEnabled());
    QVERIFY(!prevAct->isEnabled());

    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QVERIFY(closeAct->isEnabled());
    QVERIFY(!nextAct->isEnabled());

    window.openImageInNewTab(b);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    window.openImageInNewTab(c);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), c, 3000);
    QCOMPARE(window.tabCountForTest(), 3);
    QCOMPARE(window.activeTabIndexForTest(), 2);
    QVERIFY(nextAct->isEnabled());
    QVERIFY(prevAct->isEnabled());
    QVERIFY(closeOthersAct->isEnabled());

    // Next wraps 2 -> 0; Prev wraps 0 -> 2.
    nextAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QCOMPARE(window.activeTabIndexForTest(), 0);

    prevAct->trigger();
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), c, 3000);
    QCOMPARE(window.activeTabIndexForTest(), 2);

    // Close others leaves only active tab ('c').
    closeOthersAct->trigger();
    QCOMPARE(window.tabCountForTest(), 1);
    QCOMPARE(window.activeTabIndexForTest(), 0);
    QCOMPARE(window.shownPathForTest(), c);
    QVERIFY(!window.tabBarVisibleForTest());

    // Closing the last open tab closes the document and returns to blank welcome state.
    closeAct->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->isOpen(), 3000);
    QCOMPARE(window.tabCountForTest(), 1);
    QVERIFY(!closeAct->isEnabled());
}

void MainWindowTabsTest::closingWindowWithDirtyBackgroundTabCanBeCanceled() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString a = writeSolidImage(QDir(tmp.path()), QStringLiteral("win_dirty.png"), Qt::red);
    const QString b = writeSolidImage(QDir(tmp.path()), QStringLiteral("win_clean.png"), Qt::blue);

    FakeConfig cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* editSvc = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(editSvc);

    window.openImage(a);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), a, 3000);
    QImage modified(240, 180, QImage::Format_RGB32);
    modified.fill(Qt::magenta);
    QVERIFY(editSvc->applyImage(modified));

    window.openImageInNewTab(b);
    QTRY_COMPARE_WITH_TIMEOUT(window.shownPathForTest(), b, 3000);
    QCOMPARE(window.activeTabIndexForTest(), 1);
    QVERIFY(window.tabDirtyForTest(0));

    // Attempting to close the window prompts for the dirty background tab; Cancel keeps it open.
    QTimer::singleShot(40, &window, [&window] {
        auto* box = window.findChild<QDialog*>(QStringLiteral("unsavedTabEditsBox"));
        QVERIFY(box);
        auto* cancelBtn = box->findChild<QPushButton*>(QStringLiteral("cancelTabClose"));
        QVERIFY(cancelBtn);
        cancelBtn->click();
    });
    QVERIFY(!window.close());
    QVERIFY(window.isVisible());

    // Accepting Discard closes the window cleanly.
    QTimer::singleShot(40, &window, [&window] {
        auto* box = window.findChild<QDialog*>(QStringLiteral("unsavedTabEditsBox"));
        QVERIFY(box);
        auto* discardBtn = box->findChild<QPushButton*>(QStringLiteral("discardTabEdits"));
        QVERIFY(discardBtn);
        discardBtn->click();
    });
    QVERIFY(window.close());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowTabs, MainWindowTabsTest)
#include "MainWindowTabsTest.moc"
