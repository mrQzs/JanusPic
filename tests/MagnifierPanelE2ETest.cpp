// 片G1(F04/P22) 端到端:真实 MainWindow + ImageView,视图菜单「画中画放大」动作切换 →
// 面板显隐(经 objectName magnifierPanel 观察,不依赖导出符号)。仿 AerialOverlayE2E。

#include "janus/ui/MainWindow.h"
#include <QHash>

#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QGraphicsView>
#include <QImage>
#include <QLabel>
#include <QTemporaryDir>
#include <QWidget>

using namespace janus;

namespace {

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override { return v.value(k, d); }
    void set(const QString& k, const QVariant& val) override { v.insert(k, val); }
    void remove(const QString& k) override { v.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> v;
};

QString writeImage(const QDir& dir, const QString& name, QColor c) {
    QImage im(64, 48, QImage::Format_RGB32);
    im.fill(c);
    const QString p = dir.absoluteFilePath(name);
    if (!im.save(p, "PNG")) qFatal("write test image failed: %s", qPrintable(p));
    return p;
}

}  // namespace

class MagnifierPanelE2ETest : public QObject {
    Q_OBJECT
private slots:
    void menuTogglesPanelVisibility() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString p = writeImage(dir, QStringLiteral("a.png"), QColor(120, 160, 200));

        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);
        window.resize(800, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto* canvas = qobject_cast<QGraphicsView*>(window.centralWidget());
        QVERIFY(canvas);
        auto* act   = window.findChild<QAction*>(QStringLiteral("actMagnifierPanel"));
        auto* panel = window.findChild<QWidget*>(QStringLiteral("magnifierPanel"));
        QVERIFY(act && panel);
        QVERIFY(act->isCheckable());
        QVERIFY(panel->isHidden());          // 默认隐

        ctx.navigator()->setCurrent(p);
        QVERIFY(ctx.document()->open(p));
        QTRY_VERIFY_WITH_TIMEOUT(!canvas->sceneRect().isEmpty(), 5000);   // 异步解码落地

        act->setChecked(true);               // 开画中画放大
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isHidden(), 2000);   // 面板现身
        act->setChecked(false);              // 关
        QTRY_VERIFY_WITH_TIMEOUT(panel->isHidden(), 2000);    // 面板隐去
    }

    void closeButtonUnchecksAction() {
        // F04 片1:面板头部关闭钮 → 菜单动作取消勾选 + 面板隐(接线闭环)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString p = writeImage(dir, QStringLiteral("b.png"), QColor(90, 140, 60));

        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);
        window.resize(800, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto* canvas = qobject_cast<QGraphicsView*>(window.centralWidget());
        QVERIFY(canvas);
        auto* act   = window.findChild<QAction*>(QStringLiteral("actMagnifierPanel"));
        auto* panel = window.findChild<QWidget*>(QStringLiteral("magnifierPanel"));
        QVERIFY(act && panel);
        ctx.navigator()->setCurrent(p);
        QVERIFY(ctx.document()->open(p));
        QTRY_VERIFY_WITH_TIMEOUT(!canvas->sceneRect().isEmpty(), 5000);

        act->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isHidden(), 2000);
        // F04 片2:状态栏镜像段随面板开启(初始聚焦即有读数)。
        auto* sbMag = window.findChild<QLabel*>(QStringLiteral("sbMagnifier"));
        QVERIFY(sbMag);
        QTRY_VERIFY_WITH_TIMEOUT(sbMag->isVisible()
                && sbMag->text().contains(QStringLiteral("画中画")), 2000);
        auto* closeBtn =
            panel->findChild<QAbstractButton*>(QStringLiteral("magClose"));
        QVERIFY(closeBtn);
        closeBtn->click();   // B3-03:头部不显示关闭钮,程序触发同一路径
        QTRY_VERIFY_WITH_TIMEOUT(!act->isChecked(), 2000);   // 动作被取消勾选
        QTRY_VERIFY_WITH_TIMEOUT(panel->isHidden(), 2000);   // 面板隐去
        QTRY_VERIFY_WITH_TIMEOUT(!sbMag->isVisible(), 2000); // 镜像段随隐
    }

    void shortcutsAndTopLeftHudYield() {
        // F04 片3:P/G 裸键动作随面板启用;停靠左上时信息 HUD 让位。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QString p = writeImage(dir, QStringLiteral("c.png"), QColor(60, 90, 140));

        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow window(&ctx);
        window.resize(900, 700);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* canvas = qobject_cast<QGraphicsView*>(window.centralWidget());
        ctx.navigator()->setCurrent(p);
        QVERIFY(ctx.document()->open(p));
        QTRY_VERIFY_WITH_TIMEOUT(!canvas->sceneRect().isEmpty(), 5000);

        auto* act = window.findChild<QAction*>(QStringLiteral("actMagnifierPanel"));
        auto* pinAct = window.findChild<QAction*>(QStringLiteral("actMagnifierPin"));
        auto* gridAct = window.findChild<QAction*>(QStringLiteral("actMagnifierGrid"));
        QVERIFY(act && pinAct && gridAct);
        // 终轮确认:P/G 不进快捷键表(防插件重绑 ambiguous),实际按键
        // 由画布 keyPressEvent 处理;动作供程序触发,无 shortcut。
        QVERIFY(pinAct->shortcut().isEmpty());
        QVERIFY(gridAct->shortcut().isEmpty());
        QVERIFY(!pinAct->isEnabled());               // 面板关着:禁用

        act->setChecked(true);
        auto* panel = window.findChild<QWidget*>(QStringLiteral("magnifierPanel"));
        QTRY_VERIFY_WITH_TIMEOUT(!panel->isHidden(), 2000);
        QVERIFY(pinAct->isEnabled() && gridAct->isEnabled());
        auto* pinBtn  = panel->findChild<QAbstractButton*>(QStringLiteral("magPin"));
        auto* gridBtn = panel->findChild<QAbstractButton*>(QStringLiteral("magGrid"));
        QVERIFY(pinBtn && gridBtn);
        // 真实按键派发:P/G 打在画布上翻转固定/网格。
        QTest::keyClick(canvas, Qt::Key_P);
        QVERIFY(pinBtn->isChecked());                // P → 固定
        QTest::keyClick(canvas, Qt::Key_P);
        QVERIFY(!pinBtn->isChecked());
        QVERIFY(!gridBtn->isChecked());              // B3-03:默认网格关
        QTest::keyClick(canvas, Qt::Key_G);
        QVERIFY(gridBtn->isChecked());               // G → 开网格
        gridAct->trigger();                          // 程序触发路径仍可用
        QVERIFY(!gridBtn->isChecked());

        // HUD 左上让位:开图像信息 HUD → dock 面板到左上 → HUD 隐;离开恢复。
        QAction* hudAct = nullptr;
        for (QAction* a : window.findChildren<QAction*>())
            if (a->text() == QStringLiteral("信息浮层(&H)")) { hudAct = a; break; }
        QVERIFY(hudAct);
        hudAct->setChecked(true);
        auto* hud = window.findChild<QLabel*>(QStringLiteral("hudLabel"));
        QVERIFY(hud);
        QTRY_VERIFY_WITH_TIMEOUT(!hud->isHidden(), 2000);
        auto* dockBtn = panel->findChild<QAbstractButton*>(QStringLiteral("magDock"));
        QVERIFY(dockBtn);
        QTest::mouseClick(dockBtn, Qt::LeftButton);   // 右下
        QTest::mouseClick(dockBtn, Qt::LeftButton);   // 左下
        QTest::mouseClick(dockBtn, Qt::LeftButton);   // 左上
        QTRY_VERIFY_WITH_TIMEOUT(hud->isHidden(), 2000);      // HUD 让位
        QTest::mouseClick(dockBtn, Qt::LeftButton);   // 回右上
        QTRY_VERIFY_WITH_TIMEOUT(!hud->isHidden(), 2000);     // 恢复

        // 关面板:P/G 禁用。
        act->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(!pinAct->isEnabled(), 2000);

        // 视觉快照(JANUS_SNAP_DIR 门控,人工目检)。
        if (const QByteArray snap = qgetenv("JANUS_SNAP_DIR"); !snap.isEmpty()) {
            act->setChecked(true);
            QTRY_VERIFY_WITH_TIMEOUT(!panel->isHidden(), 2000);
            QTest::qWait(150);
            window.grab().save(QString::fromLocal8Bit(snap)
                               + QStringLiteral("/f04_magnifier_panel.png"));
        }
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MagnifierPanelE2E) {
    QApplication app(argc, argv);
    MagnifierPanelE2ETest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "MagnifierPanelE2ETest.moc"
