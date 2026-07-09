#pragma once

struct IWICImagingFactory;

namespace janus::core::wic {

// R1/T6.1:确保本线程 COM 可用(thread_local RAII,按 MTA 请求)。
// S_OK/S_FALSE 记账,线程退出时配对 CoUninitialize;RPC_E_CHANGED_MODE
// (线程已在 STA,如 GUI 线程)不记账不配对,COM 已可用照常返回 true。
// 仅 CoInitializeEx 真失败(E_OUTOFMEMORY 等)返回 false。
bool ensureComOnThisThread();

// 本线程 WIC 工厂(thread_local ComPtr,同线程重复取同一实例;失败
// nullptr,调用方按 open-null 走回退)。有意不用进程单例:QThreadPool
// 线程空闲过期退出会析构 thread_local 并 CoUninitialize,最后一个 MTA
// 线程退出即拆公寓,跨公寓复用旧工厂指针是理论 UB;thread_local 工厂
// 在守卫之后构造,线程退出逆序析构 ⇒ Release 先于 CoUninitialize,
// 每线程自洽(解码线程 ≤16,每线程一次 CoCreateInstance 可忽略)。
IWICImagingFactory* factory();

}  // namespace janus::core::wic
