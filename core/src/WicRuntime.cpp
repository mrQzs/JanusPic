#include "WicRuntime.h"

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace janus::core::wic {

namespace {

// thread_local RAII:构造按 MTA 请求初始化 COM,析构(线程退出)按三态
// 记账决定是否配对 CoUninitialize(设计 T6 §2.1)。
class ComThreadGuard {
public:
    ComThreadGuard() : m_hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComThreadGuard() {
        if (m_hr == S_OK || m_hr == S_FALSE) CoUninitialize();
    }
    ComThreadGuard(const ComThreadGuard&)            = delete;
    ComThreadGuard& operator=(const ComThreadGuard&) = delete;

    // RPC_E_CHANGED_MODE:线程已在其他模式公寓(GUI 线程 STA)——COM
    // 可用,但反初始化不归本守卫。
    bool usable() const noexcept {
        return m_hr == S_OK || m_hr == S_FALSE || m_hr == RPC_E_CHANGED_MODE;
    }

private:
    const HRESULT m_hr;
};

ComThreadGuard& guardForThisThread() {
    thread_local ComThreadGuard guard;
    return guard;
}

}  // namespace

bool ensureComOnThisThread() { return guardForThisThread().usable(); }

IWICImagingFactory* factory() {
    if (!ensureComOnThisThread()) return nullptr;
    // 上一行已触达守卫的 thread_local ⇒ 本 thread_local 在其后构造,
    // 线程退出逆序析构:工厂 Release 先于 CoUninitialize。
    thread_local Microsoft::WRL::ComPtr<IWICImagingFactory> s_factory = [] {
        Microsoft::WRL::ComPtr<IWICImagingFactory> f;
        (void)CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                               CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f));
        return f;
    }();
    return s_factory.Get();
}

}  // namespace janus::core::wic
