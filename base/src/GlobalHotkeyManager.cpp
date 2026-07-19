#include "janus/base/GlobalHotkeyManager.h"

#include <QMetaObject>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace janus::base {

#ifdef Q_OS_WIN

namespace {
constexpr wchar_t kWndClass[] = L"JanusGlobalHotkeyWindow";
constexpr quint32 kModNoRepeat = 0x4000;   // MOD_NOREPEAT
}  // namespace

// WndProc 桥:GWLP_USERDATA 存 manager 指针;WM_HOTKEY 认领已注册 id 后
// queued 转投 GUI 事件循环(receiver=manager,其亡后调用自动失效——无
// 析构竞态;嵌套泵栈内不同步执行业务,设计 T2)。
struct GlobalHotkeyWndProcBridge {
    static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_HOTKEY) {
            auto* mgr = reinterpret_cast<GlobalHotkeyManager*>(
                GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (mgr) {
                const int id = int(wp);
                if (mgr->m_registered.contains(id)) {
                    QMetaObject::invokeMethod(
                        mgr, [mgr, id]() { mgr->handleHotkeyMessage(id); },
                        Qt::QueuedConnection);
                }
            }
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
};

GlobalHotkeyManager::GlobalHotkeyManager(QObject* parent) : QObject(parent) {}

GlobalHotkeyManager::~GlobalHotkeyManager() {
    if (m_hwnd) {
        HWND hwnd = reinterpret_cast<HWND>(m_hwnd);
        // 先注销全部再销毁窗:UnregisterHotKey 需要活 HWND 才对称释放。
        for (auto it = m_registered.cbegin(); it != m_registered.cend(); ++it)
            ::UnregisterHotKey(hwnd, it.key());
        // 清 USERDATA:窗销毁前若有迟到 WM_HOTKEY 派发,桥拿到 null 直接丢。
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        ::DestroyWindow(hwnd);
    }
}

bool GlobalHotkeyManager::ensureWindow() {
    if (m_hwnd) return true;
    const HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = GlobalHotkeyWndProcBridge::proc;
    wc.hInstance     = inst;
    wc.lpszClassName = kWndClass;
    // 类进程级注册一次即可;并发/重复注册返回已存在错误,均可继续。
    if (!RegisterClassExW(&wc)
        && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;
    HWND hwnd = CreateWindowExW(0, kWndClass, L"", 0, 0, 0, 0, 0,
                                HWND_MESSAGE, nullptr, inst, nullptr);
    if (!hwnd) return false;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(this));
    m_hwnd = reinterpret_cast<quintptr>(hwnd);
    return true;
}

bool GlobalHotkeyManager::registerHotkey(int id, quint32 vk,
                                         quint32 modifiers) {
    if (!ensureWindow()) return false;
    HWND hwnd = reinterpret_cast<HWND>(m_hwnd);
    // 同 id 幂等更新:先注销旧注册(Windows 对同 hwnd+id 二次注册的语义
    // 不可依赖,设计 T2/一审中4)。
    if (m_registered.contains(id)) {
        ::UnregisterHotKey(hwnd, id);
        m_registered.remove(id);
    }
    const quint32 effective = modifiers | kModNoRepeat;   // 长按不连发
    if (!::RegisterHotKey(hwnd, id, effective, vk))
        return false;   // 键被他程序占用:如实上报,调用方降级不重试
    m_registered.insert(id, effective);
    return true;
}

void GlobalHotkeyManager::unregisterHotkey(int id) {
    if (!m_registered.contains(id)) return;
    if (m_hwnd)
        ::UnregisterHotKey(reinterpret_cast<HWND>(m_hwnd), id);
    m_registered.remove(id);
}

#else   // !Q_OS_WIN — stub:注册恒 false,其余 no-op

GlobalHotkeyManager::GlobalHotkeyManager(QObject* parent) : QObject(parent) {}
GlobalHotkeyManager::~GlobalHotkeyManager() = default;
bool GlobalHotkeyManager::ensureWindow() { return false; }
bool GlobalHotkeyManager::registerHotkey(int, quint32, quint32) { return false; }
void GlobalHotkeyManager::unregisterHotkey(int) {}

#endif  // Q_OS_WIN

void GlobalHotkeyManager::handleHotkeyMessage(int id) {
    // queued 到达时可能已被注销(迟到消息):再验一次登记,防幽灵触发。
    if (m_registered.contains(id)) emit hotkeyPressed(id);
}

}  // namespace janus::base
