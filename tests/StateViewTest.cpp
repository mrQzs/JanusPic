#include "StateView.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/IThemeService.h"
#include "janus/plugin/ServiceLocator.h"

#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QtTest/QtTest>

using namespace janus::ui;

namespace {
class FakeTheme : public janus::plugin::IThemeService {
public:
    janus::plugin::ThemeMode   mode()   const override { return janus::plugin::ThemeMode::Light; }
    janus::plugin::ThemeAccent accent() const override { return janus::plugin::ThemeAccent::Viewer; }
    void setMode(janus::plugin::ThemeMode) override {}
    void setAccent(janus::plugin::ThemeAccent) override {}
    QColor color(janus::plugin::ThemeToken) const override { return QColor(0x40, 0x40, 0x40); }
};
}  // namespace

class StateViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    FakeTheme* m_theme = nullptr;
private slots:
    void init() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("StateView"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_theme = new FakeTheme;
        m_ctx->services()->registerService<janus::plugin::IThemeService>(m_theme);
    }
    void cleanup() {
        m_ctx->services()->unregisterService<janus::plugin::IThemeService>();
        delete m_ctx; delete m_cfg; delete m_theme;
        m_ctx = nullptr; m_cfg = nullptr; m_theme = nullptr;
    }

    void switchesKindsAndVisibility() {
        StateView v(m_ctx);
        QCOMPARE(v.currentKindForTest(), StateView::Kind::None);
        v.showWelcome();
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Welcome);
        QVERIFY(v.isVisible());
        v.showLoading(QStringLiteral("huge.tiff"));
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Loading);
        QVERIFY(v.loadingTextForTest().contains(QStringLiteral("huge.tiff")));
        v.showError(QStringLiteral("bad.psd"), QStringLiteral("解码失败"));
        QCOMPARE(v.currentKindForTest(), StateView::Kind::Error);
        QVERIFY(v.errorTextForTest().contains(QStringLiteral("bad.psd")));
        QVERIFY(v.errorTextForTest().contains(QStringLiteral("解码失败")));
        v.clear();
        QCOMPARE(v.currentKindForTest(), StateView::Kind::None);
        QVERIFY(!v.isVisible());
    }

    void recentChipsCapAndText() {
        StateView v(m_ctx);
        QStringList paths;
        for (int i = 0; i < 8; ++i) paths << QStringLiteral("C:/pics/img%1.png").arg(i);
        v.setRecentFiles(paths);
        v.showWelcome();
        QCOMPARE(v.recentChipCountForTest(), 6);   // 截断到 6
        const auto chips = v.findChildren<QPushButton*>(QStringLiteral("stateRecentChip"));
        QVERIFY(!chips.isEmpty());
        QCOMPARE(chips.first()->text(), QStringLiteral("img0.png"));   // 文本=文件名
    }

    // Codex P2 回归：最近清空后欢迎屏 chips 必须同步清掉。
    void recentChipsClearWhenEmpty() {
        StateView v(m_ctx);
        v.setRecentFiles({QStringLiteral("C:/pics/a.png"), QStringLiteral("C:/pics/b.png")});
        v.showWelcome();
        QCOMPARE(v.recentChipCountForTest(), 2);
        v.setRecentFiles({});                       // 清空
        QCOMPARE(v.recentChipCountForTest(), 0);
    }

    // Codex P2 回归：状态层必须有不透明主题底，遮住 ImageView 深色画布。
    void hasOpaqueThemedBackground() {
        StateView v(m_ctx);
        QCOMPARE(v.backgroundForTest().alpha(), 255);                 // 不透明
        QCOMPARE(v.backgroundForTest(), QColor(0x40, 0x40, 0x40));    // 取自主题 token（FakeTheme）
    }

    // 回归：错误框为 mono 字体，其字体栈必须含 CJK 回退，
    // 否则中文错误信息/中文文件名会渲染成豆腐块（□）。
    void errorBoxMonoHasCjkFallback() {
        StateView v(m_ctx);
        v.showError(QStringLiteral("照片.psd"), QStringLiteral("解码失败：无法读取"));
        auto* box = v.findChild<QLabel*>(QStringLiteral("stateErrBox"));
        QVERIFY(box);                                                  // 错误态下错误框存在
        QVERIFY(v.styleSheet().contains(QStringLiteral("'Noto Sans SC'")));   // mono 栈含 CJK 回退
    }

    void emitsOpenAndFolderSignals() {
        StateView v(m_ctx);
        v.showWelcome();
        QSignalSpy openSpy(&v, &StateView::openRequested);
        QSignalSpy dirSpy(&v, &StateView::openFolderRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateOpenBtn"))->click();
        v.findChild<QPushButton*>(QStringLiteral("stateOpenFolderBtn"))->click();
        QCOMPARE(openSpy.count(), 1);
        QCOMPARE(dirSpy.count(), 1);
    }

    void emitsRetryAndRecentSignals() {
        StateView v(m_ctx);
        v.setRecentFiles({QStringLiteral("C:/pics/keep.jpg")});
        v.showWelcome();
        QSignalSpy recentSpy(&v, &StateView::recentActivated);
        v.findChild<QPushButton*>(QStringLiteral("stateRecentChip"))->click();
        QCOMPARE(recentSpy.count(), 1);
        QCOMPARE(recentSpy.first().first().toString(), QStringLiteral("C:/pics/keep.jpg"));

        v.showError(QStringLiteral("x.psd"), QStringLiteral("坏了"));
        QSignalSpy retrySpy(&v, &StateView::retryRequested);
        v.findChild<QPushButton*>(QStringLiteral("stateRetryBtn"))->click();
        QCOMPARE(retrySpy.count(), 1);
    }
};

QTEST_MAIN(StateViewTest)
#include "StateViewTest.moc"
