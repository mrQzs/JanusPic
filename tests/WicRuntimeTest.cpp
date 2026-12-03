// R1/T6.1(+Codex 复核修正):WicRuntime COM 基建——调用级 ComCallGuard
// RAII 三态处理 + 工厂即建即弃。弃 thread_local 方案(实现门 2 中级:
// DLL TLS 析构在 loader lock 下调 CoUninitialize 属官方禁忌;借用 STA 时
// TLS 工厂 late release)。直接编入私有源(不导出,tOpenCvImageSource
// 先例);WIC 为系统组件,双配置无门控。
#include "WicRuntime.h"

#include <QtTest>

#include <QSemaphore>
#include <QThreadPool>

#include <objbase.h>
#include <wincodec.h>   // ComPtr<IWICImagingFactory> 析构需完整类型

#include <atomic>
#include <thread>

using janus::core::wic::ComCallGuard;
using janus::core::wic::createFactory;

namespace {

bool guardAndFactoryUsable() {
    ComCallGuard com;
    if (!com.usable()) return false;
    return createFactory().Get() != nullptr;
    // 工厂 ComPtr 先于 guard 析构(栈序):Release 恒在 CoUninitialize 前。
}

}  // namespace

class WicRuntimeTest : public QObject {
    Q_OBJECT

private slots:
    void usableOnMainThread();
    void nestedGuardsOnSameThread();
    void usableOnQThreadPoolWorker();
    void usableOnStdThread();
    void repeatedCallChurn();
    void staThreadStillUsableAndIntact();
};

void WicRuntimeTest::usableOnMainThread() {
    QVERIFY(guardAndFactoryUsable());
}

void WicRuntimeTest::nestedGuardsOnSameThread() {
    // 嵌套调用(open 内层再遇 decodeFrame 等):MTA 引用计数语义,
    // 内层析构不得拆掉外层的 COM。
    ComCallGuard outer;
    QVERIFY(outer.usable());
    QVERIFY(guardAndFactoryUsable());          // 内层完整走建/用/拆
    QVERIFY(createFactory().Get() != nullptr); // 外层 COM 仍可用
}

void WicRuntimeTest::usableOnQThreadPoolWorker() {
    // 解码真实宿主:QThreadPool worker(COM 状态无保证,守卫自初始化)。
    QSemaphore done;
    std::atomic<bool> ok{false};
    QThreadPool::globalInstance()->start([&] {
        ok = guardAndFactoryUsable();
        done.release();
    });
    QVERIFY(done.tryAcquire(1, 10000));
    QVERIFY(ok.load());
}

void WicRuntimeTest::usableOnStdThread() {
    std::atomic<bool> ok{false};
    std::thread t([&] { ok = guardAndFactoryUsable(); });
    t.join();
    QVERIFY(ok.load());
}

void WicRuntimeTest::repeatedCallChurn() {
    // 反复初始化/反初始化配对(同线程 50 轮 + 跨线程 20 轮):
    // 任一轮崩溃/失败即红。调用级方案下 MTA 公寓随最后一个引用拆建,
    // 压的就是「拆了再建」路径。
    for (int i = 0; i < 50; ++i)
        QVERIFY2(guardAndFactoryUsable(),
                 qPrintable(QStringLiteral("同线程第 %1 轮失败").arg(i)));
    for (int i = 0; i < 20; ++i) {
        std::atomic<bool> ok{false};
        std::thread t([&] { ok = guardAndFactoryUsable(); });
        t.join();
        QVERIFY2(ok.load(), qPrintable(QStringLiteral("跨线程第 %1 轮失败").arg(i)));
    }
}

void WicRuntimeTest::staThreadStillUsableAndIntact() {
    // 线程已 STA(GUI 线程 QApplication/OleInitialize 情形)→ 守卫走
    // RPC_E_CHANGED_MODE 三态:不记账不配对、COM 仍可用、析构不得拆掉
    // 外部拥有的 STA。
    std::atomic<bool> comUsable{false};
    std::atomic<bool> staIntact{false};
    std::thread t([&] {
        const HRESULT sta = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        comUsable = guardAndFactoryUsable();   // 守卫已析构(作用域内)
        // 守卫若误配对 CoUninitialize 会拆本线程 STA:再次 STA 请求将报
        // S_OK(重建);公寓完好则报 S_FALSE(已在)。
        const HRESULT again = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        staIntact = (again == S_FALSE);
        if (again == S_OK || again == S_FALSE) CoUninitialize();
        if (sta == S_OK || sta == S_FALSE) CoUninitialize();
    });
    t.join();
    QVERIFY(comUsable.load());
    QVERIFY(staIntact.load());
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(WicRuntime, WicRuntimeTest)
#include "WicRuntimeTest.moc"
