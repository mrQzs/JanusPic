#include "janus/ui/MainWindow.h"
#include "janus/plugin/ThemeTypes.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/uikit/ThemeStyleSheet.h"   // S-MAIN:真 QSS 像素级勾断言
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IDocumentChangeUiService.h"

#include <QtTest>
#include <QAbstractItemModel>
#include <QApplication>
#include <QCheckBox>
#include <QToolButton>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListView>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QSignalBlocker>

using namespace janus;

namespace {

class DocumentChangeGuard final : public uikit::IDocumentChangeUiService {
public:
    bool allow = false;
    int calls = 0;
    bool confirmDocumentChange() override { ++calls; return allow; }
};

QString writeImage(const QDir& dir, const QString& name, int bytesHint, QColor color) {
    QImage image(64, 64, QImage::Format_RGB32);
    image.fill(color);

    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG"))
        qFatal("failed to write test image: %s", qPrintable(path));

    QFile file(path);
    if (file.open(QIODevice::Append))
        file.write(QByteArray(bytesHint, 'x'));
    return path;
}

QListView* thumbnailView(ui::MainWindow& window) {
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    return dock ? dock->findChild<QListView*>() : nullptr;
}

QStringList navigatorNames(core::IDirectoryNavigator* nav) {
    QStringList names;
    for (const QString& path : nav->entries())
        names << QFileInfo(path).fileName();
    return names;
}

}  // namespace

class SortingPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void pluginAddsControlsAndDrivesNavigator();
    void unloadUnderGlobalStyleSheetDoesNotCrashWindowTeardown();
};

void SortingPluginUiTest::pluginAddsControlsAndDrivesNavigator() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString small = writeImage(dir, QStringLiteral("cat-small.png"), 1, QColor(200, 40, 40));
    writeImage(dir, QStringLiteral("cat-large.png"), 300, QColor(40, 200, 40));
    writeImage(dir, QStringLiteral("dog-middle.png"), 120, QColor(40, 40, 200));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SortingPluginUi"));
    cfg.remove(QStringLiteral("plugins/sorting/sortMode"));
    cfg.remove(QStringLiteral("plugins/sorting/descending"));
    cfg.remove(QStringLiteral("plugins/sorting/filter"));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    QVERIFY(ctx.navigator()->setCurrent(small));

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    const QString pluginsDir = QDir(QCoreApplication::applicationDirPath())
                                   .absoluteFilePath(QStringLiteral("plugins"));
    plugins.scan(pluginsDir);
    QVERIFY(plugins.loadAll() >= 1);
    bool sortingLoaded = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.sorting"))
            sortingLoaded = entry.state == plugin::PluginState::Active;
    }
    QVERIFY(sortingLoaded);

    auto* combo = window.findChild<QComboBox*>(QStringLiteral("sortingSortCombo"));
    auto* desc = window.findChild<QToolButton*>(QStringLiteral("sortingDescendingButton"));
    auto* filter = window.findChild<QLineEdit*>(QStringLiteral("sortingFilterEdit"));
    QVERIFY(combo);
    QVERIFY(desc);
    QVERIFY(filter);
    // S-MAIN 坞控制条形态:控件携带全局 QSS 造型属性(minisel 壳/方框勾选)。
    QVERIFY(combo->property("janusMiniSel").toBool());
    QVERIFY(filter->property("janusMiniSel").toBool());
    // B3-09:降序是只有图标的开关,名字在读屏和悬停提示上。
    QVERIFY(desc->isCheckable());
    QVERIFY(desc->text().isEmpty() && !desc->icon().isNull());
    QCOMPARE(desc->accessibleName(), QStringLiteral("降序"));
    // 复核修正(中3):去领字后读屏须有控件名。
    QCOMPARE(combo->accessibleName(), QStringLiteral("排序方式"));
    QCOMPARE(filter->accessibleName(), QStringLiteral("筛选文件名"));
    // 复核修正(低1):领字「缩略图栏」保持行首,插件控件锚其后。
    if (auto* label = window.findChild<QLabel*>(
            QStringLiteral("dockControlsLabel"))) {
        auto* row = label->parentWidget();
        QVERIFY(row && row->layout());
        const int labelIdx = row->layout()->indexOf(label);
        const int plugIdx  = row->layout()->indexOf(combo->parentWidget());
        QVERIFY2(labelIdx == 0 && plugIdx > labelIdx,
                 "插件控件不得把领字挤出行首");
    }
    // 复核修正(中1,像素级):真 QSS 下 janusDockCheck 勾选中指示器应有 accent 实底 + 资源
    // ✓(data URI 曾全 DPR 出空图,只剩色块)。绿白青底配深青勾(白勾只有 1.5:1)。
    // 缩略条的降序改成图标开关后,用一枚独立勾选框验同一段 QSS(标注、确认框还在用)。
    {
        const QString qss = janus::uikit::generateStyleSheet(
            janus::plugin::ThemeMode::Light, janus::plugin::ThemeAccent::Viewer);
        qApp->setStyleSheet(qss);
        QCheckBox check(QStringLiteral("降序"));
        check.setProperty("janusDockCheck", true);
        check.setChecked(true);
        check.show();
        check.ensurePolished();
        QTest::qWait(30);
        const QImage shot = check.grab().toImage();
        const QColor accent = janus::uikit::tokenColor(
            janus::plugin::ThemeToken::AccentCyan, janus::plugin::ThemeMode::Light);
        const QColor tick = janus::uikit::tokenColor(
            janus::plugin::ThemeToken::TextOnAccent, janus::plugin::ThemeMode::Light);
        bool sawAccent = false, sawTick = false;
        const int side = qMin(shot.height(), 22);   // 指示器在左端
        for (int y = 0; y < side && !(sawAccent && sawTick); ++y)
            for (int x = 0; x < qMin(shot.width(), 26); ++x) {
                const QColor c = shot.pixelColor(x, y);
                if (qAbs(c.red() - accent.red()) <= 28
                    && qAbs(c.green() - accent.green()) <= 28
                    && qAbs(c.blue() - accent.blue()) <= 28)
                    sawAccent = true;
                if (qAbs(c.red() - tick.red()) <= 40 && qAbs(c.green() - tick.green()) <= 40
                    && qAbs(c.blue() - tick.blue()) <= 40)
                    sawTick = true;
            }
        qApp->setStyleSheet(QString());   // 撤全局 QSS,不污染后续用例
        QVERIFY2(sawAccent, "勾选中指示器应有 accent 实底");
        QVERIFY2(sawTick, "勾选中指示器应画出资源✓(填充上字色;data URI 曾失效)");
    }

    QListView* thumbs = thumbnailView(window);
    QVERIFY(thumbs);
    QAbstractItemModel* model = thumbs->model();
    QVERIFY(model);

    const int sizeIndex = combo->findData(QStringLiteral("size"));
    QVERIFY(sizeIndex >= 0);
    combo->setCurrentIndex(sizeIndex);
    desc->setChecked(true);
    QTRY_COMPARE_WITH_TIMEOUT(ctx.navigator()->sortMode(), QStringLiteral("size"), 2000);
    QVERIFY(ctx.navigator()->sortDescending());
    QCOMPARE(navigatorNames(ctx.navigator()),
             (QStringList{QStringLiteral("cat-large.png"),
                          QStringLiteral("dog-middle.png"),
                          QStringLiteral("cat-small.png")}));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 2000);

    auto* originalGuard = ctx.services()->get<uikit::IDocumentChangeUiService>();
    DocumentChangeGuard guard;
    ctx.services()->registerService<uikit::IDocumentChangeUiService>(&guard);
    const auto restoreGuard = qScopeGuard([&] {
        ctx.services()->registerService<uikit::IDocumentChangeUiService>(originalGuard);
    });
    const QString previousPath = ctx.navigator()->currentPath();
    filter->setText(QStringLiteral("dog"));
    QCOMPARE(guard.calls, 1);
    QCOMPARE(ctx.navigator()->currentPath(), previousPath);
    QCOMPARE(ctx.navigator()->count(), 3);
    QVERIFY(ctx.navigator()->nameFilter().isEmpty());
    QVERIFY(filter->text().isEmpty());
    QVERIFY(cfg.get(QStringLiteral("plugins/sorting/filter"), {}).toString().isEmpty());
    guard.allow = true;
    filter->setText(QStringLiteral("cat"));
    QCOMPARE(guard.calls, 1); // current cat remains visible: no leave confirmation
    QTRY_COMPARE_WITH_TIMEOUT(ctx.navigator()->count(), 2, 2000);
    QCOMPARE(ctx.navigator()->unfilteredCount(), 3);
    QCOMPARE(navigatorNames(ctx.navigator()),
             (QStringList{QStringLiteral("cat-large.png"),
                          QStringLiteral("cat-small.png")}));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 2, 2000);
    QCOMPARE(cfg.get(QStringLiteral("plugins/sorting/filter"), {}).toString(), QStringLiteral("cat"));
    // B3-09:框内显示「命中 / 总数」。
    auto* count = filter->findChild<QLabel*>(QStringLiteral("sortingFilterCount"));
    QVERIFY(count);
    QTRY_COMPARE(count->text(), QStringLiteral("2 / 3"));
    QVERIFY(!count->isHidden());

    // The main Find bar may have installed the same text in Regex mode.
    // Changing sort controls switches it back to Substring and can replace the
    // shown image, so this also needs confirmation before touching navigation.
    writeImage(dir, QStringLiteral("[ab].png"), 5, QColor(10, 20, 30));
    ctx.navigator()->refresh();
    ctx.navigator()->setNameFilter(QStringLiteral("[ab]"),
        core::IDirectoryNavigator::NameFilterMode::Regex);
    const QString beforeModeChange = ctx.navigator()->currentPath();
    {
        const QSignalBlocker blocked(filter);
        filter->setText(QStringLiteral("[ab]"));
    }
    guard.allow = false;
    desc->setChecked(!desc->isChecked());
    QCOMPARE(guard.calls, 2);
    QCOMPARE(ctx.navigator()->currentPath(), beforeModeChange);
    QCOMPARE(ctx.navigator()->nameFilter(), QStringLiteral("[ab]"));
    QCOMPARE(ctx.navigator()->nameFilterMode(), core::IDirectoryNavigator::NameFilterMode::Regex);
}

void SortingPluginUiTest::unloadUnderGlobalStyleSheetDoesNotCrashWindowTeardown() {
    // Regression for live-run exit crash (0xC0000005):
    // In app/src/main.cpp, PluginManager::unloadAll() runs after app.exec() has
    // returned (no further deleteLater() delivery) and before ~MainWindow().
    // With the global QSS active, ~QDockWidget() reparents remaining children
    // and triggers QStyleSheetStyle palette propagation (QEvent::PaletteChange).
    // Before the fix, removeThumbnailControl() only called deleteLater() and
    // RetintHost::retint called into the already-destroyed SortingPlugin.
    const QString prevStyle = qApp->styleSheet();
    const auto restoreStyle = qScopeGuard([&] { qApp->setStyleSheet(prevStyle); });
    qApp->setStyleSheet(janus::uikit::generateStyleSheet(
        janus::plugin::ThemeMode::Light, janus::plugin::ThemeAccent::Viewer));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SortingPluginShutdown"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    {
        ui::MainWindow window(&ctx);
        window.resize(900, 620);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        plugin::PluginManager plugins(&ctx);
        const QString pluginsDir = QDir(QCoreApplication::applicationDirPath())
                                       .absoluteFilePath(QStringLiteral("plugins"));
        plugins.scan(pluginsDir);
        QVERIFY(plugins.loadAll() >= 1);
        QVERIFY(window.findChild<QComboBox*>(QStringLiteral("sortingSortCombo")) != nullptr);

        // Mirror main.cpp shutdown order: unload plugins synchronously without
        // pumping the event loop, then let MainWindow destruct immediately.
        plugins.unloadAll();
        QVERIFY2(window.findChild<QComboBox*>(QStringLiteral("sortingSortCombo")) == nullptr,
                 "removeThumbnailControl must synchronously remove & destroy plugin control");
    }
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    SortingPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "SortingPluginUiTest.moc"
