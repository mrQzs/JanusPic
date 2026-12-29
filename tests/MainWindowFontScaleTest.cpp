// P25 设置「字号缩放」既有缺陷回归:应用级 QSS 的 QWidget{font-size:13px}
// 会钉死全部部件字号(样式表字体压过 QApplication::setFont,字体不传播),
// 真机实证 85%↔130% 截图逐字节一致=滑块 no-op。修复后:
//  1) 启动序(theme.apply → MainWindow 构造)按持久化缩放生成 QSS,菜单栏
//     字体像素级跟随;
//  2) MainWindow::applyFontScale(设置页滑块路径)须驱动主题服务重生成 QSS;
//  3) 存活部件经重 polish 收到 FontChange,字高派生的 chrome(窗控按钮)跟随。

#include "janus/ui/MainWindow.h"
#include "janus/ui/ThemeService.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QApplication>
#include <QHash>
#include <QMenuBar>
#include <QToolButton>

using namespace janus;

namespace {

// 内存版 IConfigStore:字号缩放键必须每例干净,不落真实 ini。
class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override {
        return m.value(k, d);
    }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

const QString kScaleKey = QStringLiteral("ui/appearance/fontScale");

// 窗控按钮宽度:字高派生的 chrome 代表(WindowControls::relayout)。
int winBtnWidth(ui::MainWindow& w) {
    auto* controls = w.findChild<QWidget*>(QStringLiteral("windowControls"));
    if (!controls) return -1;
    controls->ensurePolished();   // 触发 QSS 字体下发 → FontChange → relayout
    auto* btn = controls->findChild<QToolButton*>(QStringLiteral("winMinBtn"));
    return btn ? btn->width() : -1;
}

int menuBarFontHeight(ui::MainWindow& w) {
    w.menuBar()->ensurePolished();
    return w.menuBar()->fontMetrics().height();
}

}  // namespace

class MainWindowFontScaleTest : public QObject {
    Q_OBJECT
    // 进程原始应用字号:QApplication 字体是全局态,先跑的用例会把它放大;
    // applyFontScale 的基准在首次调用时记录(彼时字体尚未被缩放),故各例
    // 断言一律锚定这里的原始值而非「当前值」,免受槽次序影响。
    qreal m_pristinePt = 0;
private slots:
    void initTestCase() { m_pristinePt = QApplication::font().pointSizeF(); }
    void startupAppliesPersistedScaleToChrome() {
        // 复刻 main.cpp 启动序:theme.apply() 先于 MainWindow 构造。
        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::ThemeService theme(&cfg, ctx.eventBus());
        ctx.services()->registerService<plugin::IThemeService>(&theme);

        cfg.set(kScaleKey, 100);
        theme.apply();
        int baseH = 0, baseBtnW = 0;
        {
            ui::MainWindow w(&ctx);
            baseH    = menuBarFontHeight(w);
            baseBtnW = winBtnWidth(w);
            QVERIFY(baseH > 0);
#ifndef Q_OS_MACOS
            QVERIFY(baseBtnW > 0);
#else
            Q_UNUSED(baseBtnW);
#endif
        }

        cfg.set(kScaleKey, 130);
        theme.apply();
        ui::MainWindow w(&ctx);
        w.menuBar()->ensurePolished();
        QCOMPARE(w.menuBar()->font().pixelSize(), 17);       // 13px × 130% → 17px
        QVERIFY2(menuBarFontHeight(w) > baseH, "菜单栏字体度量须随缩放增大");
#ifndef Q_OS_MACOS
        QVERIFY2(winBtnWidth(w) > baseBtnW, "字高派生的窗控按钮须随缩放增大");
#endif

        ctx.services()->unregisterService<plugin::IThemeService>();
    }

    void ctorRescaleRegeneratesQss() {
        // 钉 MainWindow::applyFontScale → 主题服务重生成 QSS 的接线:
        // 键已落盘但 QSS 仍是 100% 时,构造(= 滑块路径同一函数)须刷新 QSS。
        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::ThemeService theme(&cfg, ctx.eventBus());
        ctx.services()->registerService<plugin::IThemeService>(&theme);

        cfg.set(kScaleKey, 100);
        theme.apply();
        QVERIFY(qApp->styleSheet().contains(QStringLiteral("font-size: 13px")));

        cfg.set(kScaleKey, 130);
        ui::MainWindow w(&ctx);
        QVERIFY2(qApp->styleSheet().contains(QStringLiteral("font-size: 17px")),
                 "applyFontScale 须驱动主题服务按 config 重生成缩放 QSS");
        // QApplication 字体同步放大(供直接读 qApp 字体的绘制路径):
        // 原始字号 ×130%,基准由 applyFontScale 首调记录,不随重复缩放累乘。
        QVERIFY(m_pristinePt > 0);
        QVERIFY(qAbs(QApplication::font().pointSizeF() - m_pristinePt * 1.3) < 0.01);

        ctx.services()->unregisterService<plugin::IThemeService>();
    }

    void runtimeRescaleRepolishesLiveChrome() {
        // 存活部件跟随:QSS 重应用 → 全量重 polish → FontChange 级联,
        // 菜单栏度量与字高派生 chrome 无需重建窗口即更新。
        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::ThemeService theme(&cfg, ctx.eventBus());
        ctx.services()->registerService<plugin::IThemeService>(&theme);

        cfg.set(kScaleKey, 100);
        theme.apply();
        ui::MainWindow w(&ctx);
        const int baseH    = menuBarFontHeight(w);
        const int baseBtnW = winBtnWidth(w);
        QVERIFY(baseH > 0);
#ifndef Q_OS_MACOS
        QVERIFY(baseBtnW > 0);
#else
        Q_UNUSED(baseBtnW);
#endif

        cfg.set(kScaleKey, 130);   // 滑块释放:设置页先写键……
        theme.apply();             // ……applyFontScale 随后驱动重应用(接线见上例)
        QVERIFY2(menuBarFontHeight(w) > baseH, "存活菜单栏须随重 polish 放大");
#ifndef Q_OS_MACOS
        QVERIFY2(winBtnWidth(w) > baseBtnW, "存活窗控须经 FontChange 重排放大");
#endif

        ctx.services()->unregisterService<plugin::IThemeService>();
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowFontScale, MainWindowFontScaleTest)
#include "MainWindowFontScaleTest.moc"
