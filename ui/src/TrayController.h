#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QObject>
#include <QString>

#include <functional>

class QAction;
class QMenu;
class QSystemTrayIcon;

namespace janus::base { class IConfigStore; }
namespace janus::core { class RecentFiles; }

namespace janus::ui {

class TrayFlyoutPanel;

// F14 片3:托盘胶水——持 QSystemTrayIcon + 右键原生 QMenu + 左键
// TrayFlyoutPanel,聚合为六个外发信号;**不触 MainWindow**(装配接线在
// ApplicationTray,片6)。
//
// 可用性经构造注入 probe(缺省 isSystemTrayAvailable;一审低2:不留
// 运行时覆写 setter,测试注入恒 true/false)。左键激活走 Q_INVOKABLE
// onActivated(测试直调绕真托盘);flyout 数据在每次弹出时现装配
// (RecentFiles 现读、剪贴板 formats 轻探——零像素,设计 T4)。
// 源置 ui/src;应用通过公开的 ApplicationTray 访问生命周期能力。
// 保留类导出以兼容既有模块内测试及二进制符号。
class JANUS_UI_API TrayController final : public QObject {
    Q_OBJECT
public:
    using AvailabilityProbe = std::function<bool()>;
    // 命令 id → 当前快捷键文本(含用户重绑;空 = 未绑定)。右键菜单显示真实绑定用。
    using ShortcutProvider = std::function<QString(const QString& commandId)>;

    TrayController(janus::base::IConfigStore* config,
                   janus::core::RecentFiles* recents,
                   AvailabilityProbe probe = {}, QObject* parent = nullptr);
    ~TrayController() override;

    bool isAvailable() const;             // probe()
    void setIconVisible(bool visible);    // 显隐策略由装配层驱动(片6)
    bool isIconVisible() const { return m_iconVisible; }
    // 驻留态:托盘 tooltip 与 flyout 状态行文案切换。
    void setResident(bool resident);
    // 首次驻留气泡(config ui/tray/balloonShown 记名,仅一次)。
    void showFirstResidencyBalloonOnce();
    void setShortcutProvider(ShortcutProvider provider);

    // QSystemTrayIcon::ActivationReason;Trigger=左键 toggle(latch 消费/
    // 可见即收),DoubleClick=打开主窗。测试直调。
    Q_INVOKABLE void onActivated(int reason);

    TrayFlyoutPanel* flyoutForTest() { return ensureFlyout(); }
    QMenu*           contextMenuForTest() { return m_menu; }
    QSystemTrayIcon* trayIconForTest() { return m_tray; }

signals:
    void openMainRequested();
    void openImageRequested();
    void screenshotRequested();
    void screenshotLibraryRequested();
    void clipboardOpenRequested();
    void clipboardAnnotateRequested();
    void clipboardSaveAsRequested();
    void pinClipboardRequested();
    void unlockAllPinsRequested();
    void closeAllPinsRequested();
    void recentActivated(const QString& path);
    void settingsRequested();
    void quitRequested();

private:
    TrayFlyoutPanel* ensureFlyout();
    void popupFlyout();      // 现装配数据 + popupAt(tray geometry)
    void rebuildRecentMenu();
    void rebuildPinMenu();
    void refreshMenuChrome();   // 右键菜单弹出前:图标按主题着色、截图项带上当前快捷键
    QString statusText() const;

    janus::base::IConfigStore* m_config  = nullptr;
    janus::core::RecentFiles*  m_recents = nullptr;
    AvailabilityProbe          m_probe;
    ShortcutProvider           m_shortcuts;
    QSystemTrayIcon* m_tray       = nullptr;
    QMenu*           m_menu       = nullptr;
    QMenu*           m_pinMenu    = nullptr;
    QMenu*           m_recentMenu = nullptr;
    QAction*         m_screenshotAct = nullptr;
    TrayFlyoutPanel* m_flyout     = nullptr;
    bool             m_resident    = false;
    bool             m_iconVisible = false;
};

}  // namespace janus::ui
