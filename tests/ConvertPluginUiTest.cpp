// P22 格式转换插件端到端：装载真实插件 DLL → "格式转换 / RAW 冲洗"命令在
// 变换尺寸组 → 对话框参数调节（预设 chip 联动滑杆）→ 冲洗导出写盘 +
// 配方 sidecar → 位深随格式自动校正。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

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
#include <QTemporaryDir>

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

class ConvertPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void dialogPresetExportAndBitDepth();
    // H5b:批量冲洗线程化——异步完成/进度信号/失败计数/按钮态复原,
    // 以及在飞 worker 随对话框关闭 join 不崩(DLL 卸载安全前置)。
    void batchExportRunsAsyncAndJoinsOnClose();
};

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
    ui::MainWindow window(&ctx);
    window.resize(1200, 800);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    plugin::PluginManager plugins(&ctx);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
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

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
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

    // 位深联动：JPG 态点 16-bit 应被拒（FMT_BIT jpg:[8]）。
    auto* bit16 = dlg->findChild<QPushButton*>(QStringLiteral("convertBit16"));
    auto* bit8  = dlg->findChild<QPushButton*>(QStringLiteral("convertBit8"));
    QVERIFY(bit16); QVERIFY(bit8);
    bit16->click();
    QVERIFY(bit8->isChecked());
    QVERIFY(!bit16->isChecked());
    auto* outDesc = dlg->findChild<QLabel*>(QStringLiteral("convertOutDesc"));
    QVERIFY(outDesc);
    QVERIFY2(outDesc->text().contains(QStringLiteral("不支持 16-bit")),
             qPrintable(outDesc->text()));

    // 切 TIFF → 16-bit 可选。
    auto* tiffCard = dlg->findChild<QPushButton*>(QStringLiteral("convertFmtTIFF"));
    QVERIFY(tiffCard);
    tiffCard->click();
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

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    ConvertPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ConvertPluginUiTest.moc"
