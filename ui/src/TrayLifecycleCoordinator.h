#pragma once

namespace janus::ui {

// F14 片5:驻留/退出纯决策核心(设计 T5,一审高1/高2 重构产物)。
//
// close-to-tray 需要 quitOnLastWindowClosed=false,由此「该退没退」即
// 不可达进程事故——四个环境位的组合决策集中于此,真值表全枚举单测,
// closeEvent 只负责快照输入与执行决策(片6)。
//
// 优先级:quitRequested(用户显式退出)与 savingSession(Windows 注销/
// 关机,isSavingSession 在整个会话管理关窗期间为真)无条件 QuitNow;
// 其后设置关或托盘不可用(驻留即不可达)也 QuitNow;全通过才驻留。
class TrayLifecycleCoordinator final {
public:
    struct Inputs {           // closeEvent 时刻的环境快照,全由调用方注入
        bool closeToTraySetting = false;
        bool trayAvailable     = false;
        bool quitRequested     = false;
        bool savingSession     = false;
    };
    enum class Decision { EnterResidency, QuitNow };

    static Decision decideOnClose(const Inputs& in) {
        if (in.quitRequested || in.savingSession) return Decision::QuitNow;
        if (!in.closeToTraySetting || !in.trayAvailable)
            return Decision::QuitNow;
        return Decision::EnterResidency;
    }

    // quitOnLastWindowClosed 取反值:有效驻留能力 = 设置开 ∧ 托盘可用
    //(一审高1:按能力而非单纯设置值——托盘不可用时保持隐式退出语义)。
    static bool effectiveResidencyCapable(bool setting, bool trayAvailable) {
        return setting && trayAvailable;
    }
};

}  // namespace janus::ui
