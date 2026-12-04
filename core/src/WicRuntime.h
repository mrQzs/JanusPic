#pragma once

#include "janus/base/Win32ComScope.h"
#include "janus/core/janus_core_export.h"

#include <wrl/client.h>

struct IWICImagingFactory;

namespace janus::core::wic {

// R1/T6.1(Codex 实现门复核修正,2 中级):弃 thread_local 线程级方案,
// 改调用级 RAII——
// ① janus-core 是 DLL,TLS 析构在 DLL_THREAD_DETACH/loader lock 语境
//    执行,在那里调 CoUninitialize 是官方禁忌(可能触发 codec DLL 卸载
//    → 死锁;MS DllMain best practices);
// ② 借用 STA(RPC_E_CHANGED_MODE,如 GUI 线程)时 TLS 缓存工厂的
//    Release 会晚于外部 OleUninitialize(late release,shutdown 隐患)。
// 调用级守卫全部在正常调用栈上构造/析构:完全配对、零 TLS、借用路径
// 生命周期天然短于公寓所有者。MTA 重复初始化仅引用计数递增,开销
// 相对解码可忽略。
class JANUS_CORE_API ComCallGuard {
public:
    // 按 MTA 请求初始化本线程 COM。S_OK/S_FALSE 记账,析构在同一调用栈
    // 配对 CoUninitialize;RPC_E_CHANGED_MODE(线程已 STA)不记账不配对,
    // COM 已可用。
    ComCallGuard() = default;
    ~ComCallGuard() = default;
    ComCallGuard(const ComCallGuard&)            = delete;
    ComCallGuard& operator=(const ComCallGuard&) = delete;

    // COM 是否在本线程可用(仅 CoInitializeEx 真失败时 false)。
    bool usable() const noexcept;

private:
    janus::base::ComApartmentScope m_scope{janus::base::ComApartmentModel::Mta};
};

// 新建 WIC 工厂(即建即弃,调用方 ComPtr 作用域持有,不做任何缓存——
// 缓存的两条生命周期缺陷见上;CoCreateInstance inproc 微秒级)。
// 须在 usable() 的 ComCallGuard 作用域内调用;失败返回空(调用方按
// open-null 走回退)。
JANUS_CORE_API Microsoft::WRL::ComPtr<IWICImagingFactory> createFactory();

}  // namespace janus::core::wic
