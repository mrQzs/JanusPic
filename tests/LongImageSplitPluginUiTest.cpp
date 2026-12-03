// 片H3(F09/P26) 长图分割插件端到端:装载真实插件 DLL → 触发命令弹对话框 → 控件就位、
// 「将切为 N 片」提示、导出按钮可用、点击导出弹目录框(入口通达)。切片/导出正确性由
// tSliceEngine / tLongImageSplitDialog 覆盖。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QSlider>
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
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;
using janus::test::findPluginActionByText;

namespace {

// 竖长图:主色数无关,只要够高能切多片。
QString writeTall(const QDir& dir, const QString& name) {
    QImage img(200, 900, QImage::Format_RGB32);
    for (int y = 0; y < img.height(); ++y)
        img.fill(Qt::white);   // 内容无关,占位
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            img.setPixelColor(x, y, QColor(y % 256, 128, (x + y) % 256));
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("write test image failed");
    return p;
}

}  // namespace

class LongImageSplitPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void commandOpensDialogAndExportEntry() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString img = writeTall(dir, QStringLiteral("long.png"));

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("LongSplitPluginUi"));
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
        for (const auto& e : plugins.entries())
            if (e.metadata.id == QStringLiteral("com.janus.long-image-split"))
                active = e.state == plugin::PluginState::Active;
        QVERIFY2(active, "long-image-split 插件未激活");

        auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);
        QVERIFY(ctx.navigator()->setCurrent(img));
        QVERIFY(ctx.document()->open(img));
        QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

        QAction* act = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (act = findPluginActionByText(&window, QStringLiteral("长图分割"))) != nullptr, 5000);
        act->trigger();

        QDialog* dlg = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (dlg = window.findChild<QDialog*>(QStringLiteral("longImageSplitDialog"))) != nullptr
                && dlg->isVisible(), 5000);

        // 控件就位:策略/参数/格式/提示/导出。
        QVERIFY(dlg->findChild<QWidget*>(QStringLiteral("lsStrategy")));
        QVERIFY(dlg->findChild<QSlider*>(QStringLiteral("lsParam")));
        QVERIFY(dlg->findChild<QWidget*>(QStringLiteral("lsFormat")));
        auto* info = dlg->findChild<QLabel*>(QStringLiteral("lsInfo"));
        QVERIFY(info);
        QVERIFY2(info->text().contains(QStringLiteral("片")), qPrintable(info->text()));
        auto* exportBtn = dlg->findChild<QPushButton*>(QStringLiteral("lsExport"));
        QVERIFY(exportBtn);
        QVERIFY(exportBtn->isEnabled());   // 有图 → 可导出

        // 点击导出 → 弹目录框(closer 检测并取消,验入口通达;文件写入由 tLongImageSplitDialog 覆盖)。
        bool sawDirDialog = false;
        auto* closer = new QTimer(&window);
        closer->setInterval(50);
        QObject::connect(closer, &QTimer::timeout, closer, [closer, &sawDirDialog] {
            QWidget* m = QApplication::activeModalWidget();
            if (m && QByteArray(m->metaObject()->className()).contains("QFileDialog")) {
                sawDirDialog = true;
                m->close();
                closer->stop();
                closer->deleteLater();
            }
        });
        closer->start();
        exportBtn->click();
        QTRY_VERIFY_WITH_TIMEOUT(sawDirDialog, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(QApplication::activeModalWidget() == nullptr, 5000);
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(LongImageSplitPluginUi) {
    QApplication app(argc, argv);
    LongImageSplitPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "LongImageSplitPluginUiTest.moc"
