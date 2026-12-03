// P12 缩放插件端到端：插件装载 → IResizeService 注册可用 → "调整尺寸"对话框
// 宽高联动（纵横比锁定）→ 确认后当前显示图变为目标尺寸。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/IResizeService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QMenu>
#include <QPushButton>
#include <QCheckBox>
#include <QLabel>
#include <QSlider>
#include <QSpinBox>
#include <QFile>
#include <QImageReader>
#include <QTemporaryDir>
#include <QElapsedTimer>
#include <QTimer>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name) {
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(QColor(90, 140, 60));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

using janus::test::findPluginActionByText;

}  // namespace

class ResizePluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void serviceAndDialogResizeCurrentImage();
    void staleDialogDoesNotApplyToDifferentImage();

    void presetChipsAndScaleSlider();
    void exactExportInvalidatesAndPreservesSource();
    void repeatedCloseWhilePreparingAndPluginUnload();
};

void ResizePluginUiTest::serviceAndDialogResizeCurrentImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeImage(dir, QStringLiteral("img.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ResizePluginUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool active = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.resize"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "resize 插件未激活");

    // 跨插件服务可用且按目标尺寸缩放。
    auto* svc = ctx.services()->get<plugin::IResizeService>();
    QVERIFY2(svc, "IResizeService 未注册");
    QImage probe(10, 10, QImage::Format_RGB32);
    probe.fill(Qt::white);
    QCOMPARE(svc->resize(probe, QSize(5, 5),
                         plugin::IResizeService::Algorithm::Bilinear).size(),
             QSize(5, 5));

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* resizeAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (resizeAct = findPluginActionByText(&window, QStringLiteral("调整尺寸"))) != nullptr,
        5000);
    resizeAct->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("resizeDialog"))) != nullptr
            && dlg->isVisible(), 5000);
    auto* width  = dlg->findChild<QSpinBox*>(QStringLiteral("resizeWidth"));
    auto* height = dlg->findChild<QSpinBox*>(QStringLiteral("resizeHeight"));
    QVERIFY(width);
    QVERIFY(height);
    QCOMPARE(width->value(), 64);
    QCOMPARE(height->value(), 48);

    width->setValue(32);                  // 纵横比锁定：高自动跟随 24
    QCOMPARE(height->value(), 24);

    auto* buttons = dlg->findChild<QPushButton*>(QStringLiteral("editApply"));
    QVERIFY(buttons);
    buttons->click();
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(32, 24), 5000);
    QCOMPARE(edit->currentImage().pixelColor(16, 12), QColor(90, 140, 60));
    // B7-T4:调整尺寸记成可重调的一步(编辑记录里这张卡有「调整…」)。
    auto* history = window.findChild<QAction*>(QStringLiteral("actEditHistory"));
    QVERIFY(history);
    history->setChecked(true);
    QTRY_VERIFY(window.findChild<QPushButton*>(QStringLiteral("editStepAdjust0")));
}

// 回归（Codex review P2）：对图 A 打开缩放对话框后切换到图 B，确认不得把
// A 的缩放结果盖到 B 上（accept 时校验文档路径）。
void ResizePluginUiTest::staleDialogDoesNotApplyToDifferentImage() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString a = writeImage(dir, QStringLiteral("a.png"));   // 64x48
    QImage other(40, 40, QImage::Format_RGB32);
    other.fill(QColor(10, 10, 10));
    const QString b = dir.absoluteFilePath(QStringLiteral("b.png"));
    QVERIFY(other.save(b, "PNG"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ResizePluginUiStale"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(a));
    QVERIFY(ctx.document()->open(a));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* resizeAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (resizeAct = findPluginActionByText(&window, QStringLiteral("调整尺寸"))) != nullptr,
        5000);
    resizeAct->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("resizeDialog"))) != nullptr
            && dlg->isVisible(), 5000);
    auto* width = dlg->findChild<QSpinBox*>(QStringLiteral("resizeWidth"));
    QVERIFY(width);
    width->setValue(32);

    // 对话框开着时切到 B（程序化路径，模态挡不住 API 调用）。
    QVERIFY(ctx.navigator()->setCurrent(b));
    QVERIFY(ctx.document()->open(b));
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(40, 40), 5000);

    auto* buttons = dlg->findChild<QPushButton*>(QStringLiteral("editApply"));
    QVERIFY(buttons);
    buttons->click();
    QTest::qWait(200);
    // B 的显示图必须保持 40x40，不得被 A 的 32x24 缩放结果覆盖。
    QCOMPARE(edit->currentImage().size(), QSize(40, 40));
}


// P12 扩容:尺寸预设 chips 与比例滑杆(50% 半尺寸/滑杆联动/头像解锁)。
void ResizePluginUiTest::presetChipsAndScaleSlider() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeImage(dir, QStringLiteral("img.png"));   // 64x48

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ResizePreset"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* resizeAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (resizeAct = findPluginActionByText(&window, QStringLiteral("调整尺寸"))) != nullptr,
        5000);
    resizeAct->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("resizeDialog"))) != nullptr
            && dlg->isVisible(), 5000);

    auto* w = dlg->findChild<QSpinBox*>(QStringLiteral("resizeWidth"));
    auto* h = dlg->findChild<QSpinBox*>(QStringLiteral("resizeHeight"));
    auto* lock = dlg->findChild<QCheckBox*>(QStringLiteral("resizeLockAspect"));
    auto* pct = dlg->findChild<QSlider*>(QStringLiteral("resizeScalePct"));
    QVERIFY(w && h && lock && pct);
    QCOMPARE(w->value(), 64);

    // 50% 预设(chip 序号 1)→ 32×24,滑杆同步 50。
    auto* half = dlg->findChild<QPushButton*>(QStringLiteral("resizePreset1"));
    QVERIFY(half);
    half->click();
    QCOMPARE(w->value(), 32);
    QCOMPARE(h->value(), 24);
    QCOMPARE(pct->value(), 50);

    // 比例滑杆 → 尺寸联动(200% = 128×96)。
    pct->setValue(200);
    QCOMPARE(w->value(), 128);
    QCOMPARE(h->value(), 96);

    // 手改宽度 → 滑杆回写(Codex review 中级项,resize.js 同语义)。
    w->setValue(64);
    QCOMPARE(pct->value(), 100);

    // 头像 800×800(chip 7)自动解锁比例。
    lock->setChecked(true);
    auto* avatar = dlg->findChild<QPushButton*>(QStringLiteral("resizePreset7"));
    QVERIFY(avatar);
    avatar->click();
    QVERIFY(!lock->isChecked());
    QCOMPARE(w->value(), 800);
    QCOMPARE(h->value(), 800);

    // 片11a 导出组:格式卡互斥(png 禁质量),估算随格式/质量/尺寸联动。
    auto* fmtJpg = dlg->findChild<QPushButton*>(QStringLiteral("rsFmtjpg"));
    auto* fmtPng = dlg->findChild<QPushButton*>(QStringLiteral("rsFmtpng"));
    auto* quality = dlg->findChild<QSlider*>(QStringLiteral("rsQuality"));
    auto* estimate = dlg->findChild<QLabel*>(QStringLiteral("rsEstimate"));
    QVERIFY(fmtJpg && fmtPng && quality && estimate);
    QVERIFY(fmtJpg->isChecked());              // 默认 JPG
    QVERIFY(quality->isEnabled());
    // 估算走 200ms 防抖:等首次填充。
    QTRY_VERIFY_WITH_TIMEOUT(
        estimate->text().contains(QStringLiteral("粗略估算")), 3000);
    QVERIFY(!estimate->text().contains(QStringLiteral("—")));   // 已有估算值
    const QString jpgEst = estimate->text();
    fmtPng->click();                           // 切 PNG:质量禁用,估算变化
    QVERIFY(fmtPng->isChecked());
    QVERIFY(!fmtJpg->isChecked());
    QVERIFY(!quality->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(estimate->text() != jpgEst, 3000);   // 防抖后重算

    // 片11b:导出流程——exportTo 直连写盘,尺寸=目标尺寸,提示更新。
    QTemporaryDir outDir;
    QVERIFY(outDir.isValid());
    w->setValue(48);                           // 头像预设已解锁比例:宽高分设
    h->setValue(36);
    const QString outPath =
        QDir(outDir.path()).absoluteFilePath(QStringLiteral("out.png"));
    bool exported = false;
    QVERIFY(QMetaObject::invokeMethod(dlg, "exportTo", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, exported),
                                      Q_ARG(QString, outPath)));
    QVERIFY(exported);
    QVERIFY(QFile::exists(outPath));
    QImageReader reader(outPath);
    QCOMPARE(reader.size(), QSize(48, 36));
    auto* note = dlg->findChild<QLabel*>(QStringLiteral("rsExportNote"));
    QVERIFY(note);
    QVERIFY(note->text().contains(QStringLiteral("out.png")));
    // 导出选项与批量钮存在(批量回调由插件注入,可见)。
    QVERIFY(dlg->findChild<QCheckBox*>(QStringLiteral("rsSrgb")));
    QVERIFY(dlg->findChild<QCheckBox*>(QStringLiteral("rsSuffix")));
    auto* batchBtn = dlg->findChild<QPushButton*>(QStringLiteral("rsBatch"));
    QVERIFY(batchBtn);
    QVERIFY(batchBtn->isVisibleTo(dlg));
    dlg->reject();
}

void ResizePluginUiTest::exactExportInvalidatesAndPreservesSource() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString img = writeImage(QDir(tmp.path()), QStringLiteral("original.png"));
    QFile source(img);
    QVERIFY(source.open(QIODevice::ReadOnly));
    const QByteArray originalBytes = source.readAll();
    source.close();
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ResizeExactExport"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), tmp.filePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);
    auto* action = findPluginActionByText(&window, QStringLiteral("调整尺寸"));
    QVERIFY(action);
    action->trigger();
    auto* dialog = window.findChild<QDialog*>(QStringLiteral("resizeDialog"));
    QVERIFY(dialog);
    auto* width = dialog->findChild<QSpinBox*>(QStringLiteral("resizeWidth"));
    auto* png = dialog->findChild<QPushButton*>(QStringLiteral("rsFmtpng"));
    auto* exportButton = dialog->findChild<QPushButton*>(QStringLiteral("rsExport"));
    auto* exact = dialog->findChild<QLabel*>(QStringLiteral("rsExactSize"));
    QVERIFY(width && png && exportButton && exact);
    png->click();
    width->setValue(32);
    QTRY_VERIFY_WITH_TIMEOUT(exportButton->isEnabled(), 5000);
    QVERIFY(exact->text().contains(QStringLiteral("字节")));
    QVERIFY(exact->text().contains(QStringLiteral("较原文件")));
    if (const QString path = qEnvironmentVariable("JANUS_SNAP_DIR"); !path.isEmpty()) {
        QCoreApplication::processEvents();
        QVERIFY(dialog->grab().save(path + QStringLiteral("/resize-exact-size.png")));
    }
    const quint64 oldRevision = dialog->property("exportArtifactRevision").toULongLong();
    width->setValue(40);
    QVERIFY(!exportButton->isEnabled());
    QCOMPARE(dialog->property("exportArtifactBytes").toLongLong(), qint64(0));
    width->setValue(48);
    width->setValue(24);
    QTRY_VERIFY_WITH_TIMEOUT(exportButton->isEnabled(), 5000);
    QVERIFY(dialog->property("exportArtifactRevision").toULongLong() > oldRevision);
    QCOMPARE(dialog->property("exportArtifactRevision"), dialog->property("exportRevision"));
    const qint64 bytes = dialog->property("exportArtifactBytes").toLongLong();
    const QString target = tmp.filePath(QStringLiteral("out.png"));
    bool exported = false;
    QVERIFY(QMetaObject::invokeMethod(dialog, "exportTo", Qt::DirectConnection,
        Q_RETURN_ARG(bool, exported), Q_ARG(QString, target)));
    QVERIFY(exported);
    QCOMPARE(QFileInfo(target).size(), bytes);
    QCOMPARE(QImage(target).size(), QSize(24, 18));
    QCOMPARE(QImage(target).pixelColor(12, 9), QColor(90, 140, 60));
    QVERIFY(QMetaObject::invokeMethod(dialog, "exportTo", Qt::DirectConnection,
        Q_RETURN_ARG(bool, exported), Q_ARG(QString, img)));
    QVERIFY(!exported);
    QVERIFY(source.open(QIODevice::ReadOnly));
    QCOMPARE(source.readAll(), originalBytes);
    source.close();
    const QString invalid = tmp.filePath(QStringLiteral("missing/out.png"));
    QVERIFY(QMetaObject::invokeMethod(dialog, "exportTo", Qt::DirectConnection,
        Q_RETURN_ARG(bool, exported), Q_ARG(QString, invalid)));
    QVERIFY(!exported);
    QVERIFY(dialog->findChild<QLabel*>(QStringLiteral("rsExportNote"))->text()
                .contains(QStringLiteral("导出失败")));
    // DPI and profile changes affect encoded bytes, and invalidate immediately.
    dialog->findChild<QSpinBox*>(QStringLiteral("resizeDpi"))->setValue(300);
    QVERIFY(!exportButton->isEnabled());
    QTRY_VERIFY_WITH_TIMEOUT(exportButton->isEnabled(), 5000);
    dialog->findChild<QCheckBox*>(QStringLiteral("rsSrgb"))->setChecked(false);
    QVERIFY(!exportButton->isEnabled());
    dialog->reject();
}

void ResizePluginUiTest::repeatedCloseWhilePreparingAndPluginUnload() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString img = writeImage(QDir(tmp.path()), QStringLiteral("original.png"));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ResizeClosePreparing"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), tmp.filePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);
    auto* action = findPluginActionByText(&window, QStringLiteral("调整尺寸"));
    QVERIFY(action);
    for (int cycle = 0; cycle < 12; ++cycle) {
        action->trigger();
        QDialog* dialog = nullptr;
        for (auto* candidate : window.findChildren<QDialog*>(QStringLiteral("resizeDialog")))
            if (candidate->isVisible()) dialog = candidate;
        QVERIFY(dialog);
        dialog->findChild<QSpinBox*>(QStringLiteral("resizeWidth"))->setValue(2400 + cycle);
        auto* timer = dialog->findChild<QTimer*>(QStringLiteral("resizeExactTimer"));
        QVERIFY(timer);
        // Start real work, then close before pumping its completion. Closing must
        // return immediately; the plugin-owned worker drains later on unload.
        QVERIFY(QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection));
        QElapsedTimer elapsed;
        elapsed.start();
        dialog->reject();
        QVERIFY2(elapsed.elapsed() < 250, "Closing resize waited for background encoding");
        if (cycle != 11) QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    // Keep the last deferred dialog deletion queued when unloading the DLL.
    plugins.unloadAll();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(QImage(img).size(), QSize(64, 48));
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(ResizePluginUi) {
    QApplication app(argc, argv);
    ResizePluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ResizePluginUiTest.moc"
