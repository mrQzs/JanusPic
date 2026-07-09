// R1/T6.1:WicRuntime COM 基建——thread_local RAII 三态处理 + 每线程
// WIC 工厂。直接编入私有源(不导出,tOpenCvImageSource 先例)。
// WIC 为 Windows 系统组件,Debug/Release 双配置均可用,无门控。
#include "WicRuntime.h"

#include <QtTest>

#include <QSemaphore>
#include <QThreadPool>

#include <objbase.h>

#include <atomic>
#include <thread>

using janus::core::wic::ensureComOnThisThread;
using janus::core::wic::factory;

class WicRuntimeTest : public QObject {
    Q_OBJECT

private slots:
    void factoryOnMainThread();
    void factoryStableWithinThread();
    void factoryOnQThreadPoolWorker();
    void factoryOnStdThread();
    void threadChurnStress();
    void staThreadStillUsable();
};

void WicRuntimeTest::factoryOnMainThread() {
    QVERIFY(ensureComOnThisThread());
    QVERIFY(factory() != nullptr);
}

void WicRuntimeTest::factoryStableWithinThread() {
    // 同线程重复取应是同一实例(thread_local 缓存,非每次新建)。
    auto* a = factory();
    auto* b = factory();
    QVERIFY(a != nullptr);
    QCOMPARE(a, b);
}

void WicRuntimeTest::factoryOnQThreadPoolWorker() {
    // 解码真实宿主:QThreadPool worker(COM 状态无保证,须自初始化)。
    QSemaphore done;
    std::atomic<bool> ok{false};
    QThreadPool::globalInstance()->start([&] {
        ok = ensureComOnThisThread() && factory() != nullptr;
        done.release();
    });
    QVERIFY(done.tryAcquire(1, 10000));
    QVERIFY(ok.load());
}

void WicRuntimeTest::factoryOnStdThread() {
    std::atomic<bool> ok{false};
    std::thread t([&] { ok = ensureComOnThisThread() && factory() != nullptr; });
    t.join();
    QVERIFY(ok.load());
}

void WicRuntimeTest::threadChurnStress() {
    // 线程反复建销:thread_local 守卫/工厂逆序析构(工厂 Release 先于
    // CoUninitialize)每轮走全,任一轮崩溃/失败即红。压 QThreadPool
    // 线程过期回收再新建的等价路径。
    for (int i = 0; i < 50; ++i) {
        std::atomic<bool> ok{false};
        std::thread t([&] { ok = ensureComOnThisThread() && factory() != nullptr; });
        t.join();
        QVERIFY2(ok.load(), qPrintable(QStringLiteral("第 %1 轮失败").arg(i)));
    }
}

void WicRuntimeTest::staThreadStillUsable() {
    // 线程已 STA(GUI 线程 QApplication/OleInitialize 情形)→ ensure 走
    // RPC_E_CHANGED_MODE 三态:不记账不配对、COM 仍可用、不破坏既有公寓。
    std::atomic<bool> comUsable{false};
    std::atomic<bool> staIntact{false};
    std::thread t([&] {
        const HRESULT sta = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        comUsable = ensureComOnThisThread() && factory() != nullptr;
        // ensure 若误配对 CoUninitialize 会拆掉本线程 STA:再次 STA 请求
        // 将报 S_OK(新建);公寓完好则报 S_FALSE(已在)。
        const HRESULT again = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        staIntact = (again == S_FALSE);
        if (again == S_OK || again == S_FALSE) CoUninitialize();
        if (sta == S_OK || sta == S_FALSE) CoUninitialize();
    });
    t.join();
    QVERIFY(comUsable.load());
    QVERIFY(staIntact.load());
}

QTEST_GUILESS_MAIN(WicRuntimeTest)
#include "WicRuntimeTest.moc"
