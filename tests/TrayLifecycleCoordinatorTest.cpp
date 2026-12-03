#include "TrayLifecycleCoordinator.h"

#include <QtTest>
#include <QCoreApplication>

using janus::ui::TrayLifecycleCoordinator;
using Decision = TrayLifecycleCoordinator::Decision;
using Inputs   = TrayLifecycleCoordinator::Inputs;

// F14 片5:驻留决策真值表全枚举(设计 §4:4 输入 16 组合逐一断言)。
// 唯一 EnterResidency 组合 = 设置开 ∧ 托盘可用 ∧ 非显式退出 ∧ 非注销。
class TrayLifecycleCoordinatorTest : public QObject {
    Q_OBJECT
private slots:
    void decideOnClose_data();
    void decideOnClose();
    void residencyCapableMatrix();
    void quitPathsDominateEvenWhenResidencyPossible();
};

void TrayLifecycleCoordinatorTest::decideOnClose_data() {
    QTest::addColumn<bool>("closeToTray");
    QTest::addColumn<bool>("trayAvailable");
    QTest::addColumn<bool>("quitRequested");
    QTest::addColumn<bool>("savingSession");
    QTest::addColumn<bool>("expectResidency");

    for (int mask = 0; mask < 16; ++mask) {
        const bool ct = mask & 1, ta = mask & 2, qr = mask & 4, ss = mask & 8;
        const bool residency = ct && ta && !qr && !ss;
        QTest::addRow("ct=%d ta=%d qr=%d ss=%d", int(ct), int(ta), int(qr),
                      int(ss))
            << ct << ta << qr << ss << residency;
    }
}

void TrayLifecycleCoordinatorTest::decideOnClose() {
    QFETCH(bool, closeToTray);
    QFETCH(bool, trayAvailable);
    QFETCH(bool, quitRequested);
    QFETCH(bool, savingSession);
    QFETCH(bool, expectResidency);
    const Inputs in{closeToTray, trayAvailable, quitRequested, savingSession};
    QCOMPARE(TrayLifecycleCoordinator::decideOnClose(in),
             expectResidency ? Decision::EnterResidency : Decision::QuitNow);
}

void TrayLifecycleCoordinatorTest::residencyCapableMatrix() {
    QVERIFY(TrayLifecycleCoordinator::effectiveResidencyCapable(true, true));
    QVERIFY(!TrayLifecycleCoordinator::effectiveResidencyCapable(true, false));
    QVERIFY(!TrayLifecycleCoordinator::effectiveResidencyCapable(false, true));
    QVERIFY(!TrayLifecycleCoordinator::effectiveResidencyCapable(false, false));
}

void TrayLifecycleCoordinatorTest::quitPathsDominateEvenWhenResidencyPossible() {
    // 一审高1/高2 的两条事故路径显式钉死:
    // 显式退出在驻留完全可行时仍必须 QuitNow(文件菜单/托盘退出不被拦);
    QCOMPARE(TrayLifecycleCoordinator::decideOnClose({true, true, true, false}),
             Decision::QuitNow);
    // Windows 注销在驻留完全可行时仍必须 QuitNow(不拖注销)。
    QCOMPARE(TrayLifecycleCoordinator::decideOnClose({true, true, false, true}),
             Decision::QuitNow);
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(TrayLifecycleCoordinator) {
    QCoreApplication app(argc, argv);
    TrayLifecycleCoordinatorTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "TrayLifecycleCoordinatorTest.moc"
