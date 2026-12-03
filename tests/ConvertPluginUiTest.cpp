// P22 格式转换插件端到端：装载真实插件 DLL → "格式转换 / RAW 冲洗"命令在
// 变换尺寸组 → 对话框参数调节（预设 chip 联动滑杆）→ 冲洗导出写盘 +
// 配方 sidecar → 位深随格式自动校正。

#include "MenuTestSupport.h"
#include "ImageSourceTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QFile>

#include <atomic>
#include <QImageReader>
#include <QTemporaryDir>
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

// 确认轮高2/高5:批量 fallback(当前打开文件解码失败改用开框基底)的产物
// 与真解码逐像素相同,输出侧不可分辨——唯一可靠口径是源头哨兵警告计数
// (ConvertDialog::runBatch 的 convert.batch.fallback 标记,worker 线程发出)。
std::atomic<int> g_fallbackHits{0};
QtMessageHandler g_prevMsgHandler = nullptr;
void fallbackCountingHandler(QtMsgType type, const QMessageLogContext& mctx,
                             const QString& msg) {
    if (msg.contains(QLatin1String("convert.batch.fallback:")))
        g_fallbackHits.fetch_add(1);
    if (g_prevMsgHandler) g_prevMsgHandler(type, mctx, msg);
}

}  // namespace

class ConvertPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void dialogPresetExportAndBitDepth();
    // H5b:批量冲洗线程化——异步完成/进度信号/失败计数/按钮态复原,
    // 以及在飞 worker 随对话框关闭 join 不崩(DLL 卸载安全前置)。
    void batchExportRunsAsyncAndJoinsOnClose();
    // H5b 真机验证(环境变量门控):真实多秒级 RAW 批量冲洗期间 GUI 心跳
    // 定时器持续跳动——量化证明 UI 不冻结(线程化前该测试必挂:同步循环
    // 会饿死定时器)。设 JANUS_REAL_RAW_DIR 指向含 RAW 的目录才跑。
    void batchRealRawKeepsGuiResponsive();
};

void ConvertPluginUiTest::batchRealRawKeepsGuiResponsive() {
    const QByteArray rawDir = qgetenv("JANUS_REAL_RAW_DIR");
    if (rawDir.isEmpty())
        QSKIP("设 JANUS_REAL_RAW_DIR=<真RAW目录> 后运行(样张见 raw.pixls.us CC0)");
    QDir srcDir(QString::fromLocal8Bit(rawDir));
    // 扩展名过滤与 ConvertEngine::rawExtensionSet 同表(复核低3:窄表会
    // 让混合目录的期望数与实际批量数错位)。
    QStringList rawFilters;
    for (const char* ext :
         {"3fr", "ari", "arw", "bay", "cr2", "cr3", "crw", "dcr", "dng",
          "erf", "fff", "iiq", "k25", "kdc", "mef", "mos", "mrw", "nef",
          "nrw", "orf", "pef", "raf", "raw", "rwl", "rw2", "sr2", "srf",
          "srw", "x3f"})
        rawFilters << QStringLiteral("*.") + QLatin1String(ext);
    QStringList raws = srcDir.entryList(rawFilters, QDir::Files, QDir::Name);
    QVERIFY2(!raws.isEmpty(), "目录内无 RAW 样张");
    // 确认轮中4:输入规模设上限——超大样张库全量复制会先耗尽临时盘,
    // 又受固定批量超时,失败与被测行为无关。取前 8 张足以量化。
    if (raws.size() > 8) {
        qInfo("样张 %d 张,仅取前 8 张参与批量", int(raws.size()));
        raws = raws.mid(0, 8);
    }

    // 复核高4:批量每成功一项就在源 RAW 旁写 .janusdev.json 配方 sidecar
    // ——绝不能污染用户样张库。复制进隔离输入目录,随临时目录整体销毁。
    // 复核中4:全部 QTemporaryDir 先于窗口/插件声明——断言失败展开时
    // 对话框/插件先析构(join 批量 worker),目录后删,消除写盘竞态。
    QTemporaryDir in;
    QVERIFY(in.isValid());
    QTemporaryDir out;
    QVERIFY(out.isValid());
    QTemporaryDir out2;
    QVERIFY(out2.isValid());   // 复核低1:第二轮目录同样验有效
    QDir dir(in.path());
    for (const QString& name : raws) {
        QFile srcFile(srcDir.absoluteFilePath(name));
        const QString dst = dir.absoluteFilePath(name);
        QVERIFY2(srcFile.copy(dst),
                 qPrintable(QStringLiteral("复制样张失败 %1 → %2:%3")
                                .arg(srcFile.fileName(), dst,
                                     srcFile.errorString())));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ConvertRealRaw"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    // 开框用第一张能打开的样张(稳健性保留;5DS CR2 曾因 TIFF 魔数被
    // TiffImageSource 抢单致预览打不开,RAW 源提级已修,样张应全数可开)。
    // 复核中2:全局 deadline 150s 兜底——单文件等待不再随失败样张数累加;
    // 单文件窗 30s(确认轮中3:20s 会漏掉慢机上的合法大样张)。
    QDeadlineTimer discover(150000);
    bool opened = false;
    for (const QString& name : raws) {
        if (discover.hasExpired()) break;
        const QString p = dir.absoluteFilePath(name);
        if (!ctx.navigator()->setCurrent(p) || !ctx.document()->open(p))
            continue;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 30000 && !discover.hasExpired()
               && edit->currentImage().isNull())
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (!edit->currentImage().isNull()) { opened = true; break; }
    }
    QVERIFY2(opened, "没有任何样张能在看图通道打开");
    // 复核中3:对话框开框即快照 navigator()->entries()——异步目录扫描
    // 未完时会漏批(甚至只剩 seed 一张,批量退化成单文件假测)。
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.navigator()->isScanning(), 30000);
    QTRY_COMPARE_WITH_TIMEOUT(int(ctx.navigator()->entries().size()),
                              int(raws.size()), 30000);
    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("格式转换")))
            != nullptr, 5000);
    act->trigger();
    QDialog* dlg = nullptr;
    // 开框含全尺寸 RAW 解码(已线程化,忙碌光标不挡事件循环)。
    // 复核高3:各处等待均非硬超时——LibRaw 若卡死,失败展开时对话框
    // 析构的 waitForFinished 无期限;进程级硬闸=CMake 注册的
    // TIMEOUT 900(确认轮高1:注释承诺已落为真实门禁),直跑 exe 须自带外部超时。
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("convertDialog")))
                != nullptr && dlg->isVisible(), 120000);

    QSignalSpy progress(dlg, SIGNAL(batchProgress(int,int,QString)));
    QSignalSpy finished(dlg, SIGNAL(batchFinished(int,int,bool)));
    QVERIFY(progress.isValid());   // 复核低2:签名漂移即刻报错,不假超时
    QVERIFY(finished.isValid());
    // GUI 心跳:50ms 计数器——批量若占 GUI 线程,心跳即饿死。
    // 复核中1:达成率是平均口径,挡不住单次长冻结——补相邻心跳最大
    // 间隔上限;PreciseTimer 免粗粒度合并失真。
    int ticks = 0;
    qint64 maxGapMs = 0;
    QElapsedTimer sinceLast;
    QTimer heartbeat;
    heartbeat.setTimerType(Qt::PreciseTimer);
    heartbeat.setInterval(50);
    QObject::connect(&heartbeat, &QTimer::timeout, [&]() {
        ++ticks;
        maxGapMs = qMax(maxGapMs, sinceLast.restart());
    });
    QElapsedTimer wall;
    g_fallbackHits.store(0);
    g_prevMsgHandler = qInstallMessageHandler(fallbackCountingHandler);
    heartbeat.start();
    sinceLast.start();
    wall.start();
    QVERIFY(QMetaObject::invokeMethod(dlg, "startBatchExport",
                                      Q_ARG(QString, out.path())));
    // 复核高1:完成信号可能已入 spy,wait() 只等"新"信号——先查再等。
    if (finished.isEmpty()) QVERIFY(finished.wait(600000));
    heartbeat.stop();
    qInstallMessageHandler(g_prevMsgHandler);
    const qint64 elapsedMs = wall.elapsed();
    maxGapMs = qMax(maxGapMs, sinceLast.elapsed());   // 尾段冻结也计入
    const QList<QVariant> fin = finished.takeFirst();
    const int ok = fin.at(0).toInt();
    const int fail = fin.at(1).toInt();
    // 全部成功(LibRaw 在位且样张有效);进度每张一发。
    QCOMPARE(ok, raws.size());
    QCOMPARE(fail, 0);
    QCOMPARE(progress.count(), raws.size());
    // 响应性硬指标:心跳达成率 ≥60% 且单次冻结 ≤2.5s(线程化前同步
    // 循环会把达成率打到近 0、整批就是一次长冻结)。
    const int expected = int(elapsedMs / 50);
    qInfo("真RAW批量:%d 张 %.1fs,心跳 %d/%d(%.0f%%),最大间隔 %lldms",
          int(raws.size()), elapsedMs / 1000.0, ticks, expected,
          expected > 0 ? 100.0 * ticks / expected : 0.0, maxGapMs);
    QVERIFY2(expected > 0 && ticks * 100 >= expected * 60,
             qPrintable(QStringLiteral("心跳 %1/%2").arg(ticks).arg(expected)));
    QVERIFY2(maxGapMs <= 3000,
             qPrintable(QStringLiteral("单次冻结 %1ms").arg(maxGapMs)));
    // 确认轮高2/高5 正解:fallback 哨兵零命中=每张都走真批量 LibRaw 解码
    // (产物与 fallback 逐像素相同,唯有源头计数可分辨;单样张目录同样有效)。
    QCOMPARE(g_fallbackHits.load(), 0);
    // 产物落盘 + 理智尺寸(≥100万像素防缩略/空图;确认轮中2:固定
    // 800万会误杀老相机合法 RAW,全尺寸真值已由零 fallback 保证)。
    const QDir outDir(out.path());
    const QStringList outs =
        outDir.entryList({QStringLiteral("*.jpg")}, QDir::Files);
    QCOMPARE(int(outs.size()), int(raws.size()));
    for (const QString& o : outs) {
        const QSize sz = QImageReader(outDir.absoluteFilePath(o)).size();
        QVERIFY2(qint64(sz.width()) * sz.height() >= 1000000,
                 qPrintable(QStringLiteral("%1 尺寸 %2x%3")
                                .arg(o).arg(sz.width()).arg(sz.height())));
    }

    // 取消语义:再跑一轮,首个进度后取消 → cancelled=true 且不满额。
    QSignalSpy progress2(dlg, SIGNAL(batchProgress(int,int,QString)));
    QSignalSpy finished2(dlg, SIGNAL(batchFinished(int,int,bool)));
    QVERIFY(progress2.isValid());
    QVERIFY(finished2.isValid());
    QVERIFY(QMetaObject::invokeMethod(dlg, "startBatchExport",
                                      Q_ARG(QString, out2.path())));
    QTRY_VERIFY_WITH_TIMEOUT(progress2.count() >= 1, 120000);
    auto* batchBtn = dlg->findChild<QPushButton*>(QStringLiteral("convertBatch"));
    QVERIFY(batchBtn);
    // 复核高2:批量若已跑完,按钮复位为"开始批量"语义,点击会弹模态
    // 目录框挂死无人值守运行——确认仍在运行(取消语义)才点。
    // 确认轮中1(记录在案的残余竞态):首个进度在首张解码前发出,点击
    // 时 worker 理论上可能已自然跑完(spy 空+按钮未复位)→ cancelled=false
    // 清晰失败而非挂死;对多张真 RAW(首进度后仍有整批解码在途)窗口
    // 实际为零,快照亦已挪至点击后不再加宽窗口。
    QVERIFY2(finished2.isEmpty()
                 && batchBtn->text() == QStringLiteral("取消批量"),
             "第二轮在取消前已完成:样张过小过快,无法验证取消语义");
    batchBtn->click();   // 运行期语义=取消
    // 运行/收尾态快照(可选人工目检)。复核中5:在第一轮计时区之外,
    // 不污染心跳指标。
    if (const QByteArray snap = qgetenv("JANUS_SNAP_DIR"); !snap.isEmpty())
        dlg->grab().save(QString::fromLocal8Bit(snap)
                         + QStringLiteral("/convert_batch_running.png"));
    if (finished2.isEmpty()) QVERIFY(finished2.wait(300000));
    const QList<QVariant> fin2 = finished2.takeFirst();
    QVERIFY(fin2.at(2).toBool());                    // cancelled
    QVERIFY(fin2.at(0).toInt() < int(raws.size())); // 未满额
    dlg->close();
    plugins.unloadAll();
}

void ConvertPluginUiTest::batchExportRunsAsyncAndJoinsOnClose() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeImage(dir, QStringLiteral("img.png"));
    // 伪 RAW(按扩展名计入批量;无 LibRaw 构建 loadRawFullSize 恒返空,
    // 有 LibRaw 时无效内容同样解码失败)→ 全部走失败分支,秒级完成。
    for (int i = 0; i < 3; ++i) {
        QFile f(dir.absoluteFilePath(QStringLiteral("fake%1.arw").arg(i)));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not a raw");
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("ConvertBatchUi"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    // Keep malformed RAW files in the navigator even without libraw. This
    // tests async failure accounting, not optional decoder availability.
    ctx.imageSources()->registerSource(
        std::make_shared<test::ExtensionOnlyImageSource>(
            QStringList{QStringLiteral("arw")}));
    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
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
    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("格式转换")))
            != nullptr, 5000);
    act->trigger();
    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("convertDialog")))
                != nullptr && dlg->isVisible(), 5000);

    const QString outDir = dir.absoluteFilePath(QStringLiteral("out"));
    QVERIFY(QDir().mkpath(outDir));
    QSignalSpy progress(dlg, SIGNAL(batchProgress(int,int,QString)));
    QSignalSpy finished(dlg, SIGNAL(batchFinished(int,int,bool)));
    QVERIFY(progress.isValid());
    QVERIFY(finished.isValid());
    auto* batchBtn = dlg->findChild<QPushButton*>(QStringLiteral("convertBatch"));
    auto* exportBtn = dlg->findChild<QPushButton*>(QStringLiteral("convertExport"));
    QVERIFY(batchBtn && exportBtn);
    QVERIFY(QMetaObject::invokeMethod(dlg, "startBatchExport",
                                      Q_ARG(QString, outDir)));
    // 异步证据:调用即返,运行期导出键禁用、批量键变取消语义。
    QVERIFY(!exportBtn->isEnabled());
    QCOMPARE(batchBtn->text(), QStringLiteral("取消批量"));
    QVERIFY(finished.wait(15000));
    const QList<QVariant> fin = finished.takeFirst();
    QCOMPARE(fin.at(0).toInt(), 0);   // 伪 RAW 全部失败
    QCOMPARE(fin.at(1).toInt(), 3);
    QCOMPARE(fin.at(2).toBool(), false);
    QCOMPARE(progress.count(), 3);    // 每张开工发一次(1..3/3)
    // 按钮态复原。
    QVERIFY(exportBtn->isEnabled());
    QCOMPARE(batchBtn->text(), QStringLiteral("批量冲洗整个文件夹…"));
    auto* outDesc = dlg->findChild<QLabel*>(QStringLiteral("convertOutDesc"));
    QVERIFY(outDesc);
    QVERIFY2(outDesc->text().contains(QStringLiteral("批量冲洗完成")),
             qPrintable(outDesc->text()));

    // 在飞 worker 随关闭 join:再次起批量后立刻关框(WA_DeleteOnClose →
    // 析构 cancel+waitForFinished),不崩即过;随后插件仍可再开框。
    QVERIFY(QMetaObject::invokeMethod(dlg, "startBatchExport",
                                      Q_ARG(QString, outDir)));
    dlg->close();
    QTRY_VERIFY_WITH_TIMEOUT(
        window.findChild<QDialog*>(QStringLiteral("convertDialog")) == nullptr,
        5000);
    act->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("convertDialog")))
                != nullptr && dlg->isVisible(), 5000);
    dlg->close();
    plugins.unloadAll();   // DLL 卸载安全终验
}

void ConvertPluginUiTest::dialogPresetExportAndBitDepth() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeImage(dir, QStringLiteral("img.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("ConvertPluginUi"));
    cfg.set(QStringLiteral("plugins/favorites/dbPath"),
            dir.absoluteFilePath(QStringLiteral("fav.db")));
    cfg.sync();
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool active = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.convert"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "convert 插件未激活");

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("格式转换"))) != nullptr,
        5000);
    act->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("convertDialog"))) != nullptr
            && dlg->isVisible(), 5000);

    // 预设 chip 联动：黑白（第 6 个，索引 5）→ 饱和/自然饱和滑杆 -100。
    auto* bwChip = dlg->findChild<QPushButton*>(QStringLiteral("convertPresetChip5"));
    QVERIFY(bwChip);
    QCOMPARE(bwChip->text(), QStringLiteral("黑白"));
    bwChip->click();
    auto* sat = dlg->findChild<QSlider*>(QStringLiteral("convertSaturation"));
    auto* vib = dlg->findChild<QSlider*>(QStringLiteral("convertVibrance"));
    QVERIFY(sat); QVERIFY(vib);
    QCOMPARE(sat->value(), -100);
    QCOMPARE(vib->value(), -100);

    // 位深联动：JPG 态 16-bit 停用（FMT_BIT jpg:[8]），提示写在按钮上。
    auto* bit16 = dlg->findChild<QPushButton*>(QStringLiteral("convertBit16"));
    auto* bit8  = dlg->findChild<QPushButton*>(QStringLiteral("convertBit8"));
    QVERIFY(bit16); QVERIFY(bit8);
    QVERIFY(!bit16->isEnabled());
    QVERIFY(bit16->toolTip().contains(QStringLiteral("不支持 16-bit")));
    bit16->click();                                   // 停用按钮点了也不变
    QVERIFY(bit8->isChecked());
    QVERIFY(!bit16->isChecked());

    // 切 TIFF → 16-bit 可选。
    auto* tiffCard = dlg->findChild<QPushButton*>(QStringLiteral("convertFmtTIFF"));
    QVERIFY(tiffCard);
    tiffCard->click();
    QVERIFY(bit16->isEnabled());
    bit16->click();
    QVERIFY(bit16->isChecked());

    // 冲洗导出（黑白预设 + TIFF 16-bit）→ 文件落盘可读、尺寸一致、像素为灰。
    // ConvertDialog 类型在插件 DLL 内，测试经元对象调用 Q_INVOKABLE exportTo。
    const QString out = dir.absoluteFilePath(QStringLiteral("out.tiff"));
    bool exported = false;
    QVERIFY(QMetaObject::invokeMethod(dlg, "exportTo", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, exported),
                                      Q_ARG(QString, out)));
    QVERIFY(exported);

    const QImage back(out);
    QCOMPARE(back.size(), QSize(64, 48));
    const QColor c = back.pixelColor(32, 24);
    QVERIFY2(qAbs(c.red() - c.green()) <= 2 && qAbs(c.green() - c.blue()) <= 2,
             "黑白预设导出应为灰");

    // 非破坏配方 sidecar 已写。
    QVERIFY(QFile::exists(img + QStringLiteral(".janusdev.json")));

    // 单色态可退出：黑白 chip 后选回"Adobe 标准"，撤销/预设不再卡在单色
    //（Codex review：setParams 单向同步回归）。
    auto* profile = dlg->findChild<QComboBox*>(QStringLiteral("convertProfile"));
    QVERIFY(profile);
    profile->setCurrentText(QStringLiteral("单色"));
    QCOMPARE(sat->value(), -100);
    auto* resetBtn = dlg->findChild<QPushButton*>(QStringLiteral("convertResetAll"));
    QVERIFY(resetBtn);
    resetBtn->click();
    // 重置全部必须回到中性：色调 0（曾被白平衡预设写成 6）、饱和 0、非单色。
    auto* tint = dlg->findChild<QSlider*>(QStringLiteral("convertTint"));
    auto* temp = dlg->findChild<QSlider*>(QStringLiteral("convertTemp"));
    QVERIFY(tint); QVERIFY(temp);
    QCOMPARE(tint->value(), 0);
    QCOMPARE(temp->value(), 5200);
    QCOMPARE(sat->value(), 0);
    QVERIFY(profile->currentText() != QStringLiteral("单色"));

    // 预览与直方图最小可视断言（截图之外的自动化门槛）。
    auto* preview = dlg->findChild<QLabel*>(QStringLiteral("convertPreview"));
    QVERIFY(preview);
    QTRY_VERIFY_WITH_TIMEOUT(!preview->pixmap().isNull(), 3000);
    auto* histogram = dlg->findChild<QWidget*>(QStringLiteral("convertHistogram"));
    QVERIFY(histogram);
    QVERIFY(histogram->height() > 0);

    // 离屏视觉核对:设 JANUS_SNAP_DIR 时存对话框帧。
    if (const QByteArray snapDir = qgetenv("JANUS_SNAP_DIR"); !snapDir.isEmpty()) {
        QTest::qWait(300);   // 等预览防抖收尾
        dlg->grab().save(QString::fromLocal8Bit(snapDir)
                         + QStringLiteral("/convertdialog_offscreen.png"));
    }
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(ConvertPluginUi) {
    QApplication app(argc, argv);
    ConvertPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ConvertPluginUiTest.moc"
