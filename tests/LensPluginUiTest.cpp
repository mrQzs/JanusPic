// B7-T6 镜头校正插件端到端:装载真实插件 → 打开没有 EXIF 的图 → 对话框显示「未匹配」、只剩暗角 →
// 应用后角上补亮,编辑记录里这一步能「调整…」。
#include "LensDialog.h"
#include "MenuTestSupport.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/EditToolKit.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/ui/MainWindow.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QPushButton>
#include <QTemporaryDir>

using namespace janus;

class LensPluginUiTest final : public QObject {
    Q_OBJECT
private slots:
    void unmatchedImageGetsVignettingOnly() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage base(120, 80, QImage::Format_RGB32);
        base.fill(QColor(100, 100, 100));
        const QString path = tmp.filePath(QStringLiteral("base.png"));
        QVERIFY(base.save(path, "PNG"));

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("LensPluginUi"));
        cfg.set(QStringLiteral("plugins/favorites/dbPath"), tmp.filePath(QStringLiteral("fav.db")));
        cfg.sync();
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);
        window.resize(1000, 700);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        plugin::PluginManager plugins(&ctx);
        plugins.scan(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(QStringLiteral("plugins")));
        QVERIFY(plugins.loadAll() >= 1);

        auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);
        QVERIFY(ctx.navigator()->setCurrent(path));
        QVERIFY(ctx.document()->open(path));
        QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

        QAction* act = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((act = test::findPluginActionByText(&window, QStringLiteral("镜头校正"))) != nullptr, 5000);
        act->trigger();
        QDialog* dlg = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((dlg = window.findChild<QDialog*>(QStringLiteral("lensDialog"))) != nullptr
                                     && dlg->isVisible(), 5000);
        QCOMPARE(dlg->property("lensMatched").toBool(), false);
        auto* distortion = dlg->findChild<uikit::EditSegment*>(QStringLiteral("lensDistortion"));
        auto* vignetting = dlg->findChild<uikit::EditSegment*>(QStringLiteral("lensVignetting"));
        QVERIFY(distortion && vignetting);
        QVERIFY(!distortion->isEnabled());   // 没有镜头配置:畸变不能开
        QVERIFY(vignetting->isEnabled());
        dlg->findChild<QPushButton*>(QStringLiteral("editApply"))->click();

        QTRY_VERIFY_WITH_TIMEOUT(edit->currentImage().pixelColor(0, 0).red() > 110, 5000);   // 角上补亮
        QCOMPARE(edit->currentImage().pixelColor(60, 40).red(), 100);   // 中心不变

        auto* history = window.findChild<QAction*>(QStringLiteral("actEditHistory"));
        QVERIFY(history);
        history->setChecked(true);
        QTRY_VERIFY(window.findChild<QPushButton*>(QStringLiteral("editStepAdjust0")));
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(LensPluginUi) {
    QApplication app(argc, argv);
    LensPluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "LensPluginUiTest.moc"
