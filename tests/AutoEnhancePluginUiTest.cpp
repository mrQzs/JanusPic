// P14 自动增强插件端到端：插件装载 → IAutoEnhanceService 注册可用 →
// "自动白平衡（灰世界）"命令把暖偏图中和到中性灰。

#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/IAutoEnhanceService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/ui/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QMenu>
#include <QTemporaryDir>

using namespace janus;

namespace {

QString writeSolid(const QDir& dir, const QString& name, QColor c) {
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(c);
    const QString path = dir.absoluteFilePath(name);
    if (!img.save(path, "PNG")) qFatal("failed to write test image");
    return path;
}

using janus::test::findPluginActionByText;

}  // namespace

class AutoEnhancePluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void serviceAndGrayWorldNeutralizeCast();
};

void AutoEnhancePluginUiTest::serviceAndGrayWorldNeutralizeCast() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString img = writeSolid(dir, QStringLiteral("warm.png"), QColor(180, 120, 60));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("AutoEnhancePluginUi"));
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
        if (entry.metadata.id == QStringLiteral("com.janus.auto-enhance"))
            active = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(active, "auto-enhance 插件未激活");

    // 跨插件服务可用：灰世界恒可用，对暖偏纯色输出中性灰。
    auto* svc = ctx.services()->get<plugin::IAutoEnhanceService>();
    QVERIFY2(svc, "IAutoEnhanceService 未注册");
    QVERIFY(svc->strategyAvailable(plugin::IAutoEnhanceService::Strategy::GrayWorld));
    QImage probeIn(8, 8, QImage::Format_RGB32);
    probeIn.fill(QColor(180, 120, 60));
    const QImage probe = svc->enhance(
        probeIn, plugin::IAutoEnhanceService::Strategy::GrayWorld);
    QVERIFY(qAbs(probe.pixelColor(0, 0).red() - 120) <= 2);

    auto* edit = ctx.services()->get<ui::IImageEditUiService>();
    QVERIFY(edit);
    QVERIFY(ctx.navigator()->setCurrent(img));
    QVERIFY(ctx.document()->open(img));
    QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

    QAction* grayAct = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (grayAct = findPluginActionByText(&window, QStringLiteral("灰世界"))) != nullptr, 5000);
    grayAct->trigger();

    // 暖偏 (180,120,60) → 灰世界中和到 ~(120,120,120)。
    QTRY_VERIFY_WITH_TIMEOUT(
        qAbs(edit->currentImage().pixelColor(32, 24).red() - 120) <= 3, 5000);
    const QColor c = edit->currentImage().pixelColor(32, 24);
    QVERIFY(qAbs(c.green() - 120) <= 3);
    QVERIFY(qAbs(c.blue() - 120) <= 3);
    // B7-T4:记成参数步骤(卡片亮着、不是像素步骤的暗卡),但没有可调参数,不给「调整…」。
    auto* history = window.findChild<QAction*>(QStringLiteral("actEditHistory"));
    QVERIFY(history);
    history->setChecked(true);
    QWidget* card = nullptr;
    QTRY_VERIFY((card = window.findChild<QWidget*>(QStringLiteral("editStep0"))) != nullptr);
    QCOMPARE(card->property("janusEditStep").toString(), QStringLiteral("on"));
    QVERIFY(!window.findChild<QWidget*>(QStringLiteral("editStepAdjust0")));
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    AutoEnhancePluginUiTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "AutoEnhancePluginUiTest.moc"
