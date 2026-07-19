#pragma once

#include "janus/base/janus_base_export.h"

#include <QHash>
#include <QObject>

namespace janus::base {

// F14:全局热键管理器——RegisterHotKey 绑定自建 HWND_MESSAGE 消息窗,
// WM_HOTKEY 在消息窗 **WndProc** 收取(而非 Qt native event filter:原生
// 文件对话框等外部嵌套消息泵不经 Qt 泵,WndProc 才是全路径收敛点,设计
// T2/一审中2),经 QueuedConnection 转投 GUI 事件循环后 emit(嵌套泵栈内
// 同步操作窗口有重入险)。
//
// 契约:MOD_NOREPEAT 自动并入(长按不连发);同 id 重复注册=先注销再注册
// (幂等更新);键被他程序占用返回 false(调用方降级,不重试);析构注销
// 全部 id 并销毁消息窗。须在 GUI 线程构造/使用(消息窗随构造线程队列)。
// 非 Windows 平台为 stub(注册恒 false)。
class JANUS_BASE_API GlobalHotkeyManager : public QObject {
    Q_OBJECT
public:
    // 与 Win32 MOD_* 数值一致,直接透传(头文件不引 windows.h)。
    enum Modifier : quint32 {
        Alt     = 0x0001,
        Control = 0x0002,
        Shift   = 0x0004,
        Win     = 0x0008,
    };

    explicit GlobalHotkeyManager(QObject* parent = nullptr);
    ~GlobalHotkeyManager() override;

    // vk = Win32 虚拟键码(如 'J'、VK_F13);modifiers = Modifier 按位或。
    bool registerHotkey(int id, quint32 vk, quint32 modifiers);
    void unregisterHotkey(int id);

    // 测试缝:消息窗 HWND(0=尚未创建);PostMessageW 全链路集成测试目标。
    quintptr messageWindowForTest() const { return m_hwnd; }
    // 测试缝:实际传给 RegisterHotKey 的 modifiers 记账值(验 MOD_NOREPEAT)。
    quint32 effectiveModifiersForTest(int id) const {
        return m_registered.value(id, 0);
    }

signals:
    void hotkeyPressed(int id);

private:
    bool ensureWindow();
    void handleHotkeyMessage(int id);   // WndProc → queued → 此处 emit

    quintptr             m_hwnd = 0;
    QHash<int, quint32>  m_registered;   // id → 实际 modifiers(含 NOREPEAT)

#ifdef Q_OS_WIN
    friend struct GlobalHotkeyWndProcBridge;
#endif
};

}  // namespace janus::base
