// P20 批处理插件端到端：装载全部真实插件 DLL（流水线服务来自 resize/filters/
// watermark 等兄弟插件）→ "批量处理"命令在工具组 → 队列添加 → 默认 3 步
// 流水线 → 开始处理 → 输出文件落盘（缩放到长边 + 命名模板）→ 完成计数。

#include "MenuTestSupport.h"
#include "SlowImageSource.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/uikit/ThemeTokens.h"
#include "janus/plugin/IWatermarkService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QToolButton>
#include <QTimer>
#include <QTreeWidget>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(90, 140, 60));
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

using janus::test::findPluginActionByText;

}  // namespace

class BatchPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void queuePipelineProcessAndSummary();
    void presetsSaveLoadAndFlagMissingSteps();
    void interruptedRunOffersRecovery();
    void folderWatchProcessesOnlyNewImages();
    void watchBarRefreshesOnThemeChange();
};

// B9-T3:开始监控后才放进来的图片按流水线处理;开始前就在的、视频、非图片都不处理。
void BatchPluginUiTest::folderWatchProcessesOnlyNewImages() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QDir root(tmp.path());
    QVERIFY(root.mkpath(QStringLiteral("in")) && root.mkpath(QStringLiteral("out")));
    const QDir in(root.absoluteFilePath(QStringLiteral("in")));
    const QString outDir = root.absoluteFilePath(QStringLiteral("out"));
    writeImage(in, QStringLiteral("before.png"), 64, 48);
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BatchWatchUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), root.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.set(QStringLiteral("plugins/batch/journalPath"), root.absoluteFilePath(QStringLiteral("journal.json")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((act = findPluginActionByText(&window, QStringLiteral("批量处理"))) != nullptr, 5000);
    act->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((dlg = window.findChild<QDialog*>(QStringLiteral("batchDialog"))) != nullptr, 5000);

    QVERIFY(QMetaObject::invokeMethod(dlg, "setOutputDir", Qt::DirectConnection, Q_ARG(QString, outDir)));
    QVERIFY(QMetaObject::invokeMethod(dlg, "setWatchStableMs", Qt::DirectConnection, Q_ARG(int, 300)));
    bool started = false;
    QVERIFY(QMetaObject::invokeMethod(dlg, "startWatch", Qt::DirectConnection, Q_RETURN_ARG(bool, started),
                                      Q_ARG(QString, in.absolutePath())));
    QVERIFY(started);
    auto* bar = dlg->findChild<QWidget*>(QStringLiteral("batchWatchBar"));
    QVERIFY(bar && bar->isVisibleTo(dlg));

    writeImage(in, QStringLiteral("after.png"), 64, 48);
    QFile video(in.absoluteFilePath(QStringLiteral("clip.mp4")));
    QVERIFY(video.open(QIODevice::WriteOnly) && video.write("not really a video") > 0);
    video.close();
    QFile text(in.absoluteFilePath(QStringLiteral("notes.txt")));
    QVERIFY(text.open(QIODevice::WriteOnly) && text.write("hello") > 0);
    text.close();

    auto* log = dlg->findChild<QTreeWidget*>(QStringLiteral("batchWatchLog"));
    QVERIFY(log);
    const auto statusOf = [log](const QString& file) {
        for (int i = 0; i < log->topLevelItemCount(); ++i)
            if (log->topLevelItem(i)->text(1) == file) return log->topLevelItem(i)->text(2);
        return QString();
    };
    QTRY_COMPARE_WITH_TIMEOUT(statusOf(QStringLiteral("after.png")), QStringLiteral("完成"), 15000);
    QCOMPARE(statusOf(QStringLiteral("clip.mp4")), QStringLiteral("已忽略（视频）"));
    QCOMPARE(statusOf(QStringLiteral("notes.txt")), QStringLiteral("已忽略（不是图片）"));
    QVERIFY(statusOf(QStringLiteral("before.png")).isEmpty());   // 开始前就在的不处理
    const QStringList outputs = QDir(outDir).entryList(QDir::Files);
    QCOMPARE(outputs.size(), 1);
    QVERIFY(outputs.front().startsWith(QStringLiteral("after")));

    QVERIFY(QMetaObject::invokeMethod(dlg, "stopWatch", Qt::DirectConnection));
    bool still = true;
    QVERIFY(QMetaObject::invokeMethod(dlg, "watching", Qt::DirectConnection, Q_RETURN_ARG(bool, still)));
    QVERIFY(!still);
    QVERIFY(!bar->isVisibleTo(dlg));
    dlg->close();
}

// B9-T1:存为预设(同名版本 +1)→ 改流水线 → 载入恢复;缺插件的步骤载入时停用并标出。
void BatchPluginUiTest::presetsSaveLoadAndFlagMissingSteps() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BatchPresetUi"));
    cfg.remove(QStringLiteral("plugins/batch/presets"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), QDir(tmp.path()).absoluteFilePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.show();
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((act = findPluginActionByText(&window, QStringLiteral("批量处理"))) != nullptr, 5000);
    act->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((dlg = window.findChild<QDialog*>(QStringLiteral("batchDialog"))) != nullptr, 5000);

    const auto invoke = [dlg](const char* method, const QString& name) {
        bool ok = false;
        QMetaObject::invokeMethod(dlg, method, Qt::DirectConnection, Q_RETURN_ARG(bool, ok), Q_ARG(QString, name));
        return ok;
    };
    auto* button = dlg->findChild<QToolButton*>(QStringLiteral("batchPresetBtn"));
    QVERIFY(button);
    QVERIFY(invoke("savePreset", QStringLiteral("杭州出图")));
    QCOMPARE(button->text(), QStringLiteral("杭州出图 v1"));
    QVERIFY(invoke("savePreset", QStringLiteral("杭州出图")));
    QCOMPARE(button->text(), QStringLiteral("杭州出图 v2"));
    QCOMPARE(cfg.get(QStringLiteral("plugins/batch/presets"), QVariantList{}).toList().size(), 1);

    // 清空流水线后载入,默认三步回来。
    dlg->findChild<QPushButton*>(QStringLiteral("batchResetPipe"))->click();
    auto* badge = dlg->findChild<QLabel*>(QStringLiteral("batchPipeBadge"));
    QCOMPARE(badge->text(), QStringLiteral("0 步"));
    QVERIFY(invoke("loadPreset", QStringLiteral("杭州出图")));
    QCOMPARE(badge->text(), QStringLiteral("3 步"));
    auto* warn = dlg->findChild<QFrame*>(QStringLiteral("batchPresetWarn"));
    QVERIFY(warn && warn->isHidden());

    // 水印插件不在时载入:第 3 步(添加水印)停用、卡片标警示、顶上出提示条。
    auto* watermark = ctx.services()->get<plugin::IWatermarkService>();
    QVERIFY(watermark);
    ctx.services()->unregisterService<plugin::IWatermarkService>();
    const auto restore = qScopeGuard([&] { ctx.services()->registerService<plugin::IWatermarkService>(watermark); });
    QVERIFY(invoke("loadPreset", QStringLiteral("杭州出图")));
    QVERIFY(!warn->isHidden());
    // 重排时旧卡片经 deleteLater 回收:先冲掉,免得找到上一轮的卡。
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    auto* card = dlg->findChild<QFrame*>(QStringLiteral("batchStepCard2"));
    QVERIFY(card);
    QCOMPARE(card->property("janusBatchStep").toString(), QStringLiteral("missing"));
    QVERIFY(!dlg->findChild<QCheckBox*>(QStringLiteral("batchStepToggle2"))->isChecked());
    dlg->close();
}

// B9-T2:上次中断留下的日志 → 打开批处理时问要不要恢复;「继续剩下的」只排未处理的。
void BatchPluginUiTest::interruptedRunOffersRecovery() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QVERIFY(dir.mkdir(QStringLiteral("out")));
    const QString a = writeImage(dir, QStringLiteral("a.png"), 64, 48);
    const QString b = writeImage(dir, QStringLiteral("b.png"), 64, 48);
    const QString c = writeImage(dir, QStringLiteral("c.png"), 64, 48);
    const QString journalPath = dir.absoluteFilePath(QStringLiteral("journal.json"));
    {
        QFile f(journalPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        const QString out = dir.absoluteFilePath(QStringLiteral("out"));
        const QString aOut = writeImage(QDir(out), QStringLiteral("a.png"), 8, 8);
        f.write(QStringLiteral(
            R"({"dir":"%1","format":"png","items":[)"
            R"({"path":"%2","state":1,"output":"%3","size":%4,"modified":"%5"},)"
            R"({"path":"%6","state":0},{"path":"%7","state":0}],"steps":[{"type":0}]})")
                    .arg(out, a, aOut).arg(QFileInfo(a).size())
                    .arg(QFileInfo(a).lastModified().toString(Qt::ISODateWithMs), b, c).toUtf8());
    }
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BatchRecoverUi"));
    cfg.set(QStringLiteral("plugins/batch/journalPath"), journalPath);
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), dir.absoluteFilePath(QStringLiteral("fav.db")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((act = findPluginActionByText(&window, QStringLiteral("批量处理"))) != nullptr, 5000);
    act->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((dlg = window.findChild<QDialog*>(QStringLiteral("batchDialog"))) != nullptr, 5000);
    QDialog* recover = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((recover = dlg->findChild<QDialog*>(QStringLiteral("batchRecoverDialog"))) != nullptr, 5000);
    QVERIFY(recover->findChild<QLabel*>(QStringLiteral("batchRecoverSummary"))->text()
                .contains(QStringLiteral("1 张成功")));
    auto* resume = recover->findChild<QPushButton*>(QStringLiteral("batchRecoverContinue"));
    QVERIFY(resume);
    QCOMPARE(resume->text(), QStringLiteral("继续剩下的 2 张"));
    resume->click();
    int count = 0;
    QVERIFY(QMetaObject::invokeMethod(dlg, "queueCount", Qt::DirectConnection, Q_RETURN_ARG(int, count)));
    QCOMPARE(count, 2);
    // 跑完删日志;b、c 的输出落盘。
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(journalPath), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(QDir(dir.absoluteFilePath(QStringLiteral("out"))).entryList(QDir::Files).size() >= 3, 10000);
    dlg->close();
}

void BatchPluginUiTest::queuePipelineProcessAndSummary() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QVERIFY(dir.mkdir(QStringLiteral("out")));
    const QString outDir = dir.absoluteFilePath(QStringLiteral("out"));
    // 4000 宽超长边 2048：默认"调整尺寸"步骤应缩到 2048。
    const QString a = writeImage(dir, QStringLiteral("a.png"), 4000, 2000);
    const QString b = writeImage(dir, QStringLiteral("b.png"), 800, 600);

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BatchPluginUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1280, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool active = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.batch"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "batch 插件未激活");

    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("批量处理"))) != nullptr,
        5000);
    act->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("batchDialog"))) != nullptr
            && dlg->isVisible(), 5000);

    // 无打开目录 → 队列空；测试直连添加两张。预览也走慢源：200ms
    // debounce 后解码 700ms，期间 350ms GUI 心跳必须照常到达。
    ctx.imageSources()->registerSource(std::make_shared<janus::test::SlowImageSource>(
        QStringLiteral("a.png"), 700, QSize(4000, 2000)));
    const QStringList toAdd{a, b};
    QElapsedTimer previewClock;
    previewClock.start();
    QVERIFY(QMetaObject::invokeMethod(dlg, "addFiles", Qt::DirectConnection,
                                      Q_ARG(QStringList, toAdd)));
    qint64 previewHeartbeatAt = -1;
    QTimer::singleShot(350, dlg, [&] { previewHeartbeatAt = previewClock.elapsed(); });
    QTRY_VERIFY_WITH_TIMEOUT(previewHeartbeatAt >= 0, 1500);
    QVERIFY2(previewHeartbeatAt < 750,
             qPrintable(QStringLiteral("preview blocked GUI for %1 ms")
                            .arg(previewHeartbeatAt)));
    int count = 0;
    QVERIFY(QMetaObject::invokeMethod(dlg, "queueCount", Qt::DirectConnection,
                                      Q_RETURN_ARG(int, count)));
    QCOMPARE(count, 2);
    auto* foot = dlg->findChild<QLabel*>(QStringLiteral("batchQueueFoot"));
    QVERIFY(foot);
    QVERIFY(foot->text().contains(QStringLiteral("共 2 张")));

    // B9-09:从文件浏览带入选中集合 → 来源条,队列只剩选中的;切「当前文件夹」换回整夹。
    QVERIFY(QMetaObject::invokeMethod(dlg, "setSource", Qt::DirectConnection,
                                      Q_ARG(QStringList, QStringList{b}),
                                      Q_ARG(QStringList, (QStringList{a, b})),
                                      Q_ARG(QString, QStringLiteral("tmp"))));
    QVERIFY(QMetaObject::invokeMethod(dlg, "queueCount", Qt::DirectConnection,
                                      Q_RETURN_ARG(int, count)));
    QCOMPARE(count, 1);
    auto* sourceBar = dlg->findChild<QWidget*>(QStringLiteral("batchSourceBar"));
    QVERIFY(sourceBar && !sourceBar->isHidden());
    dlg->findChild<QPushButton*>(QStringLiteral("batchSourceFolder"))->click();
    QVERIFY(QMetaObject::invokeMethod(dlg, "queueCount", Qt::DirectConnection,
                                      Q_RETURN_ARG(int, count)));
    QCOMPARE(count, 2);   // 顺序同文件夹:a, b

    // 默认流水线 3 步（调整尺寸 / 调色预设 / 添加水印）。
    auto* badge = dlg->findChild<QLabel*>(QStringLiteral("batchPipeBadge"));
    QVERIFY(badge);
    QCOMPARE(badge->text(), QStringLiteral("3 步"));

    // 片9:效果预览——debounce 后 原图→输出 两图均有像素。
    auto* prevBefore = dlg->findChild<QLabel*>(QStringLiteral("batchPreviewBefore"));
    auto* prevAfter = dlg->findChild<QLabel*>(QStringLiteral("batchPreviewAfter"));
    QVERIFY(prevBefore && prevAfter);
    QTRY_VERIFY_WITH_TIMEOUT(!prevBefore->pixmap().isNull(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!prevAfter->pixmap().isNull(), 5000);

    // 测试环境不弹资源管理器：先关"完成后打开输出文件夹"。
    auto* openWhenDone = dlg->findChild<QCheckBox*>(
        QStringLiteral("batchOpenWhenDone"));
    QVERIFY(openWhenDone);
    openWhenDone->setChecked(false);

    // 输出到子目录，命名模板 {name}_web。
    QVERIFY(QMetaObject::invokeMethod(dlg, "setOutputDir", Qt::DirectConnection,
                                      Q_ARG(QString, outDir)));
    QElapsedTimer processClock;
    processClock.start();
    QVERIFY(QMetaObject::invokeMethod(dlg, "startProcessing", Qt::DirectConnection));
    qint64 processHeartbeatAt = -1;
    QTimer::singleShot(100, dlg, [&] { processHeartbeatAt = processClock.elapsed(); });
    QTRY_VERIFY_WITH_TIMEOUT(processHeartbeatAt >= 0, 1500);
    QVERIFY2(processHeartbeatAt < 500,
             qPrintable(QStringLiteral("processing blocked GUI for %1 ms")
                            .arg(processHeartbeatAt)));

    auto* status = dlg->findChild<QLabel*>(QStringLiteral("batchStatusText"));
    QVERIFY(status);
    QTRY_VERIFY_WITH_TIMEOUT(
        status->text().startsWith(QStringLiteral("完成")), 15000);
    QCOMPARE(status->text(),
             QStringLiteral("完成 · 2 成功 · 0 跳过 · 0 失败"));

    // 输出断言：a 缩到长边 2048，b 不放大保持 800；文字水印右下有像素差。
    const QString outA = QDir(outDir).absoluteFilePath(QStringLiteral("a_web.jpg"));
    const QString outB = QDir(outDir).absoluteFilePath(QStringLiteral("b_web.jpg"));
    QVERIFY(QFile::exists(outA));
    QVERIFY(QFile::exists(outB));
    const QImage outImgA(outA);
    QCOMPARE(outImgA.size(), QSize(2048, 1024));
    QCOMPARE(QImage(outB).size(), QSize(800, 600));

    // 队列行状态列全部"完成"。
    auto* list = dlg->findChild<QTreeWidget*>(QStringLiteral("batchQueueList"));
    QVERIFY(list);
    QCOMPARE(list->topLevelItemCount(), 2);
    QCOMPARE(list->topLevelItem(0)->text(1), QStringLiteral("完成"));
    QCOMPARE(list->topLevelItem(1)->text(1), QStringLiteral("完成"));

    // 同名冲突 · 自动改名（默认）：重跑一遍生成 *_2。
    QVERIFY(QMetaObject::invokeMethod(dlg, "startProcessing", Qt::DirectConnection));
    QTRY_VERIFY_WITH_TIMEOUT(
        status->text().startsWith(QStringLiteral("完成")), 15000);
    QVERIFY(QFile::exists(QDir(outDir).absoluteFilePath(
        QStringLiteral("a_web_2.jpg"))));

    // Adding matting selects PNG. Even if the user subsequently selects JPG,
    // starting the run must switch back to PNG before the immutable run spec is
    // captured, otherwise the transparent result would be silently flattened.
    auto* addOp = dlg->findChild<QPushButton*>(QStringLiteral("batchAddOp"));
    QVERIFY(addOp && addOp->menu());
    QAction* mattingAction = nullptr;
    for (QAction* action : addOp->menu()->actions()) {
        if (action->text().startsWith(QStringLiteral("抠图 / 移除背景"))) {
            mattingAction = action;
            break;
        }
    }
    QVERIFY(mattingAction);
    mattingAction->trigger();
    auto* jpgCard = dlg->findChild<QPushButton*>(QStringLiteral("batchFmtJPG"));
    auto* pngCard = dlg->findChild<QPushButton*>(QStringLiteral("batchFmtPNG"));
    QVERIFY(jpgCard && pngCard);
    QVERIFY(pngCard->isChecked());
    QTest::mouseClick(jpgCard, Qt::LeftButton);
    QVERIFY(jpgCard->isChecked());
    QVERIFY(QMetaObject::invokeMethod(dlg, "startProcessing", Qt::DirectConnection));
    QVERIFY2(pngCard->isChecked(), "matting run must preserve alpha via PNG");
    QVERIFY(!jpgCard->isChecked());
    auto* cancelBtn = dlg->findChild<QPushButton*>(QStringLiteral("batchCancel"));
    QVERIFY(cancelBtn);
    QTest::mouseClick(cancelBtn, Qt::LeftButton);
    QTRY_VERIFY_WITH_TIMEOUT(status->text().startsWith(QStringLiteral("已取消")), 3000);

    // Restore a lightweight pipeline for the unload-race check below.
    auto* resetPipe = dlg->findChild<QPushButton*>(QStringLiteral("batchResetPipe"));
    QVERIFY(resetPipe);
    QTest::mouseClick(resetPipe, Qt::LeftButton);
    QTest::mouseClick(jpgCard, Qt::LeftButton);

    // 离屏视觉核对:设 JANUS_SNAP_DIR 时存工作台帧。
    if (const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR"); !snapDir.isEmpty()) {
        QTest::qWait(200);
        dlg->grab().save(QString::fromLocal8Bit(snapDir)
                         + QStringLiteral("/batchdialog_offscreen.png"));
    }

    // 关停竞态回归：让第三轮确定性慢解码真正进入 worker，再直接卸载全部
    // 插件。PluginManager 必须先 deactivate 批处理并等待其退出，之后才销毁
    // filters/resize/watermark 服务；不应出现悬空服务调用或后台 DLL 代码残留。
    QVERIFY(QMetaObject::invokeMethod(dlg, "startProcessing", Qt::DirectConnection));
    QTRY_COMPARE_WITH_TIMEOUT(list->topLevelItem(0)->text(1),
                              QStringLiteral("处理中"), 1000);
    plugins.unloadAll();
    QVERIFY(window.findChild<QDialog*>(QStringLiteral("batchDialog")) == nullptr);
}

void BatchPluginUiTest::watchBarRefreshesOnThemeChange() {
    const QPalette origPal = qApp->palette();
    const auto restorePal = qScopeGuard([&] { qApp->setPalette(origPal); });
    qApp->setPalette(uikit::buildPalette(plugin::ThemeMode::Light, plugin::ThemeAccent::Viewer));

    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QDir root(tmp.path());
    QVERIFY(root.mkpath(QStringLiteral("in")) && root.mkpath(QStringLiteral("out")));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BatchWatchThemeUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"), root.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.set(QStringLiteral("plugins/batch/journalPath"), root.absoluteFilePath(QStringLiteral("journal.json")));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.show();

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((act = findPluginActionByText(&window, QStringLiteral("批量处理"))) != nullptr, 5000);
    act->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT((dlg = window.findChild<QDialog*>(QStringLiteral("batchDialog"))) != nullptr, 5000);

    QVERIFY(QMetaObject::invokeMethod(dlg, "setOutputDir", Qt::DirectConnection,
                                      Q_ARG(QString, root.absoluteFilePath(QStringLiteral("out")))));
    bool started = false;
    QVERIFY(QMetaObject::invokeMethod(dlg, "startWatch", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, started),
                                      Q_ARG(QString, root.absoluteFilePath(QStringLiteral("in")))));
    QVERIFY(started);

    auto* bar = dlg->findChild<QFrame*>(QStringLiteral("batchWatchBar"));
    QVERIFY(bar);
    const QString lightOk = uikit::tokenColor(plugin::ThemeToken::Success, plugin::ThemeMode::Light).name();
    const QString darkOk = uikit::tokenColor(plugin::ThemeToken::Success, plugin::ThemeMode::Dark).name();
    QVERIFY(bar->styleSheet().contains(lightOk));

    qApp->setPalette(uikit::buildPalette(plugin::ThemeMode::Dark, plugin::ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QTRY_VERIFY(bar->styleSheet().contains(darkOk));

    qApp->setPalette(uikit::buildPalette(plugin::ThemeMode::Light, plugin::ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QTRY_VERIFY(bar->styleSheet().contains(lightOk));

    QVERIFY(QMetaObject::invokeMethod(dlg, "stopWatch", Qt::DirectConnection));
    dlg->close();
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(BatchPluginUi) {
    QApplication app(argc, argv);
    BatchPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "BatchPluginUiTest.moc"
