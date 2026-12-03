// 设计稿 B2-12(Windows 11 贴靠布局):真实窗口上对自己的 HWND 发 WM_NCHITTEST 与
// 非客户区鼠标消息(不注入系统输入),核对最大化键报 HTMAXBUTTON、悬停 / 按下外观、
// 点击切换最大化,以及最大化后坐标按客户区换算、全屏时不报最大化键。

#include "janus/ui/MainWindow.h"
#include <QHash>
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"

#include <QtTest>
#include <QAction>
#include <QIcon>
#include <QImage>
#include <QMenuBar>
#include <QPixmap>
#include <QToolButton>
#include <QWindow>

#include <windows.h>

using namespace janus;

namespace {
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

// 控件内一点 → 屏幕物理坐标打包成 lParam。
LPARAM screenParam(QWidget& window, QWidget* widget, QPoint inWidget) {
    const qreal dpr = window.devicePixelRatioF();
    const QPoint inWindow = widget->mapTo(&window, inWidget);
    POINT pt{LONG(std::lround(inWindow.x() * dpr)), LONG(std::lround(inWindow.y() * dpr))};
    ClientToScreen(reinterpret_cast<HWND>(window.winId()), &pt);
    return MAKELPARAM(pt.x, pt.y);
}

LRESULT hit(QWidget& window, LPARAM where) {
    return SendMessageW(reinterpret_cast<HWND>(window.winId()), WM_NCHITTEST, 0, where);
}
}  // namespace

class MainWindowSnapLayoutTest : public QObject {
    Q_OBJECT
private slots:
    void maxButtonReportsHtMaxButtonAndToggles();
};

void MainWindowSnapLayoutTest::maxButtonReportsHtMaxButtonAndToggles() {
    Config cfg;
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    const HWND hwnd = reinterpret_cast<HWND>(window.winId());
    auto* maxBtn = window.findChild<QToolButton*>(QStringLiteral("winMaxBtn"));
    auto* closeBtn = window.findChild<QToolButton*>(QStringLiteral("winCloseBtn"));
    QVERIFY(maxBtn && closeBtn);

    const LPARAM onMax = screenParam(window, maxBtn, maxBtn->rect().center());
    QCOMPARE(hit(window, onMax), LRESULT(HTMAXBUTTON));
    QCOMPARE(hit(window, screenParam(window, maxBtn, QPoint(maxBtn->width() / 2, 0))),
             LRESULT(HTMAXBUTTON));   // 贴上缘也是最大化键,不是缩放边
    QCOMPARE(hit(window, screenParam(window, closeBtn, closeBtn->rect().center())),
             LRESULT(HTCLIENT));
    QCOMPARE(hit(window, screenParam(window, &window, QPoint(window.width() - 2, window.height() - 2))),
             LRESULT(HTBOTTOMRIGHT));

    // 悬停 / 离开 → 最大化圆钮提亮 / 复原(样式拿不到非客户区悬停,圆钮直接换图)。
    const auto ball = [maxBtn] { return maxBtn->icon().pixmap(maxBtn->iconSize()).toImage(); };
    const QImage idle = ball();
    QVERIFY(!idle.isNull());
    SendMessageW(hwnd, WM_NCMOUSEMOVE, HTMAXBUTTON, onMax);
    QVERIFY(ball() != idle);
    SendMessageW(hwnd, WM_NCMOUSELEAVE, 0, 0);
    QCOMPARE(ball(), idle);

    // 按下 + 抬起 = 点击:切到最大化,再点还原。
    SendMessageW(hwnd, WM_NCMOUSEMOVE, HTMAXBUTTON, onMax);
    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTMAXBUTTON, onMax);
    QVERIFY(ball() != idle);
    SendMessageW(hwnd, WM_NCLBUTTONUP, HTMAXBUTTON, onMax);
    QTRY_VERIFY(window.isMaximized());
    QCOMPARE(maxBtn->accessibleName(), QStringLiteral("还原"));

    // 最大化后客户区相对窗口矩形内缩一圈边框:按客户区换算,最大化键仍命中、无缩放边。
    QTRY_VERIFY(maxBtn->isVisible());
    const LPARAM onMaxMaximized = screenParam(window, maxBtn, maxBtn->rect().center());
    QCOMPARE(hit(window, onMaxMaximized), LRESULT(HTMAXBUTTON));
    QCOMPARE(hit(window, screenParam(window, maxBtn, QPoint(maxBtn->width() / 2, 0))),
             LRESULT(HTMAXBUTTON));
    QCOMPARE(hit(window, screenParam(window, closeBtn, QPoint(closeBtn->width() - 1, 0))),
             LRESULT(HTCLIENT));   // 屏幕右上角就是关闭键
    SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTMAXBUTTON, onMaxMaximized);
    SendMessageW(hwnd, WM_NCLBUTTONUP, HTMAXBUTTON, onMaxMaximized);
    QTRY_VERIFY(!window.isMaximized());

    // 只抬起不按下(从别处拖进来松手)不算点击。
    SendMessageW(hwnd, WM_NCLBUTTONUP, HTMAXBUTTON, onMax);
    QTest::qWait(100);
    QVERIFY(!window.isMaximized());

    // 全屏:窗控随菜单栏收起,同一位置不再报最大化键。
    auto* fullscreen = window.findChild<QAction*>(QStringLiteral("daily.fullscreen"));
    QVERIFY(fullscreen);
    fullscreen->trigger();
    QTRY_VERIFY(window.isFullScreen());
    QVERIFY(hit(window, onMax) != LRESULT(HTMAXBUTTON));
    fullscreen->trigger();
    QTRY_VERIFY(!window.isFullScreen());
}

QTEST_MAIN(MainWindowSnapLayoutTest)
#include "MainWindowSnapLayoutTest.moc"
