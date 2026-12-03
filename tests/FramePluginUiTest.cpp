// P18 边框插件端到端：插件装载 → IFrameService 注册可用（确定性加框）→
// "加边框"对话框设四边宽度 → 确认后显示图扩张且边框为设定色。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/IFrameService.h"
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
#include <QMenu>
#include <QPushButton>
#include <QTimer>
#include <QSpinBox>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeSolid(const QDir& dir, const QString& name, QColor c) {
    QImage img(40, 30, QImage::Format_RGB32);
    img.fill(c);
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

using janus::test::findPluginActionByText;

}  // namespace

class FramePluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void serviceAndDialogAddBorder();
};

void FramePluginUiTest::serviceAndDialogAddBorder() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeSolid(dir, QStringLiteral("base.png"), QColor(50, 120, 200));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("FramePluginUi"));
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
        if (entry.metadata.id == QStringLiteral("com.janus.frame"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "frame 插件未激活");

    // 跨插件服务：确定性加框（10px 黑边）。
    auto* svc = ctx.services()->get<plugin::IFrameService>();
    QVERIFY2(svc, "IFrameService 未注册");
    QImage probe(20, 20, QImage::Format_ARGB32); probe.fill(Qt::white);
    plugin::IFrameService::Spec ps;
    ps.left = ps.top = ps.right = ps.bottom = 10;
    ps.color = QColor(0, 0, 0);
    const QImage framed = svc->applyFrame(probe, ps);
    QCOMPARE(framed.size(), QSize(40, 40));
    QCOMPARE(framed.pixelColor(2, 2), QColor(0, 0, 0));        // 边框黑
    QCOMPARE(framed.pixelColor(20, 20), QColor(255, 255, 255)); // 内部白

    auto* edit = ctx.services()->get<uikit::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);
    QCOMPARE(edit->currentImage().size(), QSize(40, 30));

    QAction* act = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (act = findPluginActionByText(&window, QStringLiteral("加边框"))) != nullptr, 5000);
    act->trigger();

    QDialog* dlg = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (dlg = window.findChild<QDialog*>(QStringLiteral("frameDialog"))) != nullptr
            && dlg->isVisible(), 5000);
    auto* left = dlg->findChild<QSpinBox*>(QStringLiteral("frLeft"));
    QVERIFY(left);
    for (const char* n : {"frLeft", "frTop", "frRight", "frBottom"})
        dlg->findChild<QSpinBox*>(QString::fromLatin1(n))->setValue(5);

    auto* buttons = dlg->findChild<QPushButton*>(QStringLiteral("editApply"));
    QVERIFY(buttons);
    buttons->click();

    // 显示图扩张 5px 四边 → 50x40。
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(50, 40), 5000);
    QCOMPARE(edit->currentImage().pixelColor(25, 20), QColor(50, 120, 200));  // 中心原图

    // B7-T4:编辑记录里「调整…」带着 5px 打开边框对话框,改成 8px 后从原图重算。
    auto* history = window.findChild<QAction*>(QStringLiteral("actEditHistory"));
    QVERIFY(history);
    history->setChecked(true);
    QPushButton* adjust = nullptr;
    QTRY_VERIFY((adjust = window.findChild<QPushButton*>(QStringLiteral("editStepAdjust0"))) != nullptr);
    int restoredLeft = -1;
    QTimer::singleShot(0, &window, [&restoredLeft] {
        auto* again = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (!again) return;
        restoredLeft = again->findChild<QSpinBox*>(QStringLiteral("frLeft"))->value();
        for (const char* n : {"frLeft", "frTop", "frRight", "frBottom"})
            again->findChild<QSpinBox*>(QString::fromLatin1(n))->setValue(8);
        again->findChild<QPushButton*>(QStringLiteral("editApply"))->click();
    });
    adjust->click();
    QCOMPARE(restoredLeft, 5);
    QTRY_COMPARE_WITH_TIMEOUT(edit->currentImage().size(), QSize(56, 46), 5000);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(FramePluginUi) {
    QApplication app(argc, argv);
    FramePluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "FramePluginUiTest.moc"
