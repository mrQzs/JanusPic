#include "janus/base/GlobalHotkeyManager.h"

#include <QtTest>
#include <QCoreApplication>
#include <QScopeGuard>
#include <QSignalSpy>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

using namespace janus;

// F14 片1:全局热键。RegisterHotKey 是 Win32 层,offscreen 平台插件无关,
// 全部真注册可测;派发链路(消息窗 WndProc → queued 信号)用 PostMessageW
// 走真消息泵验证(设计 §5:非手喂,覆盖窗创建/过滤/转发整链)。
// 键位用 F13/F14(0x7C/0x7D,物理键盘不存在)防真按键串扰与占用冲突。
class GlobalHotkeyManagerTest : public QObject {
    Q_OBJECT
private slots:
#ifdef Q_OS_WIN
    void registerSucceedsForRareKey();
    void conflictingRegistrationReturnsFalse();
    void reRegisterSameIdIsIdempotentUpdate();
    void noRepeatModifierAlwaysAdded();
    void postedHotkeyMessageEmitsSignal();
    void sentMessageDefersEmissionToEventLoop();
    void queuedEmissionDroppedAfterUnregister();
    void queuedEmissionSafeAfterDestruction();
    void foreignHwndMessageIgnored();
    void unregisterStopsEmission();
    void destructorReleasesSystemRegistration();
#endif
#ifdef Q_OS_MACOS
    void carbonRegisterConflictAndRelease();
#endif
#ifdef Q_OS_LINUX
    void waylandSessionReturnsFalseWithoutPortal();
#endif
    void nonWinOrSmokeConstruct();
};

#ifdef Q_OS_WIN

void GlobalHotkeyManagerTest::registerSucceedsForRareKey() {
    base::GlobalHotkeyManager mgr;
    QVERIFY(mgr.registerHotkey(1, 0x7C /*VK_F13*/,
                               base::GlobalHotkeyManager::Control
                                   | base::GlobalHotkeyManager::Alt));
    QVERIFY(mgr.messageWindowForTest() != 0);   // 惰性消息窗已建
    mgr.unregisterHotkey(1);
}

void GlobalHotkeyManagerTest::conflictingRegistrationReturnsFalse() {
    base::GlobalHotkeyManager first;
    base::GlobalHotkeyManager second;
    QVERIFY(first.registerHotkey(1, 0x7C,
                                 base::GlobalHotkeyManager::Control
                                     | base::GlobalHotkeyManager::Alt));
    // 热键系统全局:同 vk+modifiers 被他窗持有 → 必须如实 false(设计 §6-3:
    // 失败不弹错不重试,调用方降级)。
    QVERIFY(!second.registerHotkey(1, 0x7C,
                                   base::GlobalHotkeyManager::Control
                                       | base::GlobalHotkeyManager::Alt));
}

void GlobalHotkeyManagerTest::reRegisterSameIdIsIdempotentUpdate() {
    base::GlobalHotkeyManager mgr;
    QVERIFY(mgr.registerHotkey(1, 0x7C, base::GlobalHotkeyManager::Control));
    // 同 id 换键:先注销旧再注册新(设计 T2 幂等更新),旧键随即可被他人拿走。
    QVERIFY(mgr.registerHotkey(1, 0x7D /*VK_F14*/,
                               base::GlobalHotkeyManager::Control));
    base::GlobalHotkeyManager other;
    QVERIFY(other.registerHotkey(9, 0x7C, base::GlobalHotkeyManager::Control));
}

void GlobalHotkeyManagerTest::noRepeatModifierAlwaysAdded() {
    base::GlobalHotkeyManager mgr;
    QVERIFY(mgr.registerHotkey(1, 0x7C, base::GlobalHotkeyManager::Control));
    // MOD_NOREPEAT(0x4000)自动并入(设计 T2:长按不连发)。记账值可查。
    QCOMPARE(mgr.effectiveModifiersForTest(1) & 0x4000u, 0x4000u);
}

void GlobalHotkeyManagerTest::postedHotkeyMessageEmitsSignal() {
    base::GlobalHotkeyManager mgr;
    QVERIFY(mgr.registerHotkey(7, 0x7C, base::GlobalHotkeyManager::Control));
    QSignalSpy spy(&mgr, &base::GlobalHotkeyManager::hotkeyPressed);
    // 真消息泵全链路:Post 到消息窗 → Qt 泵 Dispatch → WndProc → queued 信号。
    QVERIFY(::PostMessageW(reinterpret_cast<HWND>(mgr.messageWindowForTest()),
                           WM_HOTKEY, 7, 0));
    QVERIFY(spy.wait(2000));
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toInt(), 7);
}

void GlobalHotkeyManagerTest::sentMessageDefersEmissionToEventLoop() {
    // 复核修正回归(片1中):PostMessage+wait 无法证明「业务被排队」——改
    // SendMessageW 同步穿透 WndProc,返回即 WndProc 栈已走完:此刻信号必须
    // 还没发(排队证明);处理事件循环后才到达。改回同步 emit 此用例必红。
    base::GlobalHotkeyManager mgr;
    QVERIFY(mgr.registerHotkey(7, 0x7C, base::GlobalHotkeyManager::Control));
    QSignalSpy spy(&mgr, &base::GlobalHotkeyManager::hotkeyPressed);
    ::SendMessageW(reinterpret_cast<HWND>(mgr.messageWindowForTest()),
                   WM_HOTKEY, 7, 0);
    QCOMPARE(spy.count(), 0);            // WndProc 内不同步执行业务(设计 T2)
    QCoreApplication::processEvents();
    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toInt(), 7);
}

void GlobalHotkeyManagerTest::queuedEmissionDroppedAfterUnregister() {
    // 「已入队、随后注销」窗口:queued 到达时二次验登记,防幽灵触发。
    base::GlobalHotkeyManager mgr;
    QVERIFY(mgr.registerHotkey(7, 0x7C, base::GlobalHotkeyManager::Control));
    QSignalSpy spy(&mgr, &base::GlobalHotkeyManager::hotkeyPressed);
    ::SendMessageW(reinterpret_cast<HWND>(mgr.messageWindowForTest()),
                   WM_HOTKEY, 7, 0);     // 此刻已入队
    mgr.unregisterHotkey(7);             // 入队后注销
    QCoreApplication::processEvents();
    QCOMPARE(spy.count(), 0);
}

void GlobalHotkeyManagerTest::queuedEmissionSafeAfterDestruction() {
    // 「已入队、随后析构」:receiver=manager 的 queued 调用随对象销毁被
    // 移除(QObject 析构清待处理 meta 调用),处理事件不得 UAF。
    {
        base::GlobalHotkeyManager mgr;
        QVERIFY(mgr.registerHotkey(7, 0x7C,
                                   base::GlobalHotkeyManager::Control));
        ::SendMessageW(reinterpret_cast<HWND>(mgr.messageWindowForTest()),
                       WM_HOTKEY, 7, 0);
    }   // 析构:队列项失效
    QCoreApplication::processEvents();   // 不崩即过
    QVERIFY(true);
}

void GlobalHotkeyManagerTest::foreignHwndMessageIgnored() {
    // 未注册 id 的 WM_HOTKEY 到达消息窗(理论不可能,防御性):不发信号。
    base::GlobalHotkeyManager mgr;
    QVERIFY(mgr.registerHotkey(7, 0x7C, base::GlobalHotkeyManager::Control));
    QSignalSpy spy(&mgr, &base::GlobalHotkeyManager::hotkeyPressed);
    QVERIFY(::PostMessageW(reinterpret_cast<HWND>(mgr.messageWindowForTest()),
                           WM_HOTKEY, 999, 0));
    QVERIFY(!spy.wait(300));
    QCOMPARE(spy.count(), 0);
}

void GlobalHotkeyManagerTest::unregisterStopsEmission() {
    base::GlobalHotkeyManager mgr;
    QVERIFY(mgr.registerHotkey(7, 0x7C, base::GlobalHotkeyManager::Control));
    mgr.unregisterHotkey(7);
    QSignalSpy spy(&mgr, &base::GlobalHotkeyManager::hotkeyPressed);
    QVERIFY(::PostMessageW(reinterpret_cast<HWND>(mgr.messageWindowForTest()),
                           WM_HOTKEY, 7, 0));
    QVERIFY(!spy.wait(300));   // 已注销 id 的迟到消息被丢弃
}

void GlobalHotkeyManagerTest::destructorReleasesSystemRegistration() {
    {
        base::GlobalHotkeyManager mgr;
        QVERIFY(mgr.registerHotkey(1, 0x7C,
                                   base::GlobalHotkeyManager::Control
                                       | base::GlobalHotkeyManager::Alt));
    }   // 析构:注销全部 + DestroyWindow
    base::GlobalHotkeyManager fresh;
    // 键已释放 → 新 manager 可注册(析构对称性的系统级证明)。
    QVERIFY(fresh.registerHotkey(1, 0x7C,
                                 base::GlobalHotkeyManager::Control
                                     | base::GlobalHotkeyManager::Alt));
}

#endif   // Q_OS_WIN

#ifdef Q_OS_MACOS
void GlobalHotkeyManagerTest::carbonRegisterConflictAndRelease() {
    {
        base::GlobalHotkeyManager mgr;
        QVERIFY(mgr.registerHotkey(1, 0x7C /* F13 */,
                                   base::GlobalHotkeyManager::Control
                                       | base::GlobalHotkeyManager::Alt));
        base::GlobalHotkeyManager second;
        QVERIFY(!second.registerHotkey(2, 0x7C /* F13 */,
                                       base::GlobalHotkeyManager::Control
                                           | base::GlobalHotkeyManager::Alt));
        mgr.unregisterHotkey(1);
        QVERIFY(second.registerHotkey(2, 0x7C /* F13 */,
                                      base::GlobalHotkeyManager::Control
                                          | base::GlobalHotkeyManager::Alt));
        second.unregisterHotkey(2);
    }
    base::GlobalHotkeyManager fresh;
    QVERIFY(fresh.registerHotkey(3, 0x7C /* F13 */,
                                 base::GlobalHotkeyManager::Control
                                     | base::GlobalHotkeyManager::Alt));
    fresh.unregisterHotkey(3);
}
#endif

#ifdef Q_OS_LINUX
void GlobalHotkeyManagerTest::waylandSessionReturnsFalseWithoutPortal() {
    const auto saveEnv = [](const char* k) {
        return qMakePair(qEnvironmentVariableIsSet(k), qEnvironmentVariable(k));
    };
    const auto restoreEnv = [](const char* k, const QPair<bool, QString>& v) {
        if (v.first) qputenv(k, v.second.toUtf8());
        else qunsetenv(k);
    };
    const auto prevWayland = saveEnv("WAYLAND_DISPLAY");
    const auto prevSession = saveEnv("XDG_SESSION_TYPE");
    const auto prevQpa = saveEnv("QT_QPA_PLATFORM");
    const auto guard = qScopeGuard([&] {
        restoreEnv("WAYLAND_DISPLAY", prevWayland);
        restoreEnv("XDG_SESSION_TYPE", prevSession);
        restoreEnv("QT_QPA_PLATFORM", prevQpa);
    });

    qputenv("WAYLAND_DISPLAY", "wayland-test-0");
    qputenv("XDG_SESSION_TYPE", "wayland");
    qputenv("QT_QPA_PLATFORM", "wayland");

    base::GlobalHotkeyManager mgr;
    QVERIFY(!mgr.registerHotkey(1, 'J',
                                base::GlobalHotkeyManager::Control
                                    | base::GlobalHotkeyManager::Alt));
}
#endif

void GlobalHotkeyManagerTest::nonWinOrSmokeConstruct() {
    // 全平台:裸构造/析构不崩(非 Win 为 stub;Win 未注册时无消息窗)。
    base::GlobalHotkeyManager mgr;
    QCOMPARE(mgr.messageWindowForTest(), quintptr(0));
    mgr.unregisterHotkey(42);   // 未注册 id 的注销是 no-op
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(GlobalHotkeyManager) {
    QCoreApplication app(argc, argv);
    GlobalHotkeyManagerTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "GlobalHotkeyManagerTest.moc"
