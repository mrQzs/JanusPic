#pragma once

#include <QPixmap>
#include <QRect>
#include <QString>
#include <QVector>
#include <QWidget>

class QKeyEvent;
class QHideEvent;
class QLabel;
class QTimer;
class QVBoxLayout;

namespace janus::ui {

// F14 片2:托盘左键快捷面板(设计稿 #flyout,HUD 深底悬浮)。
//
// 纯呈现件:数据经 setter 注入,动作以信号外发,零业务调用(托盘装配在
// TrayController〔片3〕,主窗接线在片6)。
//
// 载体 Qt::Popup(设计 T1):关闭由 Qt 鼠标 grab 接管(点外自动关,
// QMenu/QComboBox 同型),不依赖 activateWindow 成败;show 前
// SetForegroundWindow 查返回值,失败仅日志(15s 自动收起+托盘再点
// toggle 双兜底)。toggle 因果 latch:仅「非程序化隐藏且鼠标落在最近一次
// popupAt 的托盘矩形内」(=这次隐藏正是托盘按下所致)才置;Esc 与一切
// 显式 hide 走 suppress,不误吞后续点击(三审中1)。
class TrayFlyoutPanel final : public QWidget {
    Q_OBJECT
public:
    struct RecentItem {
        QString path;       // recentActivated 载荷
        QString title;      // 文件名(等宽渲染)
        QString subtitle;   // 「JPG · 今天 09:41」
        int     seed = 0;   // 占位色块相位(设计稿渐变,零解码)
    };

    explicit TrayFlyoutPanel(QWidget* parent = nullptr);

    void setRecents(const QVector<RecentItem>& items);   // 只呈现前 3
    void setClipboardAvailable(bool hasImage);   // 轻量卡显隐(零像素,T4)
    void setStatusLine(const QString& text);     // 「后台运行中 · 2.0.0」

    // 多屏定位并弹出(设计 T8 回退链:trayRect 屏→鼠标屏→主屏→不弹)。
    void popupAt(const QRect& trayIconGeometry);

    // 一次性 toggle latch(读后清)。TrayController 在 activated(Trigger)
    // 到达时调:true=本次点击已把面板关了,勿重弹。
    bool consumeTrayToggleLatch();

    void dismiss();   // 程序化收起(suppress latch;controller/动作统一入口)

    // 纯几何可测缝(复核修正片2中3):高缩放/小屏下面板可能大于可用区,
    // 直接 std::clamp 会 lo>hi 触 UB——尺寸先钳,位置手写夹取(超界贴边)。
    static QSize  boundedPanelSize(const QSize& want, const QSize& avail);
    static QPoint clampedPopupPosition(const QRect& avail, const QRect& tray,
                                       const QSize& panel);

    void setAutoDismissForTest(int ms);   // 缩短 15s 兜底供测试

signals:
    void openImageRequested();
    void screenshotRequested();
    void clipboardOpenRequested();   // 快速操作「剪贴板」与卡「打开」共用
    void recentActivated(const QString& path);
    void settingsRequested();
    void quitRequested();

protected:
    void keyPressEvent(QKeyEvent* e) override;   // Esc → suppress + hide
    void hideEvent(QHideEvent* e) override;      // 因果 latch 判定
    void showEvent(QShowEvent* e) override;      // 起自动收起计时
    void paintEvent(QPaintEvent*) override;      // HUD 圆角深底 + 发丝描边
    void enterEvent(QEnterEvent* e) override;    // 交互中:重置自动收起

private:
    void hideSuppressed();      // 程序化隐藏统一入口(动作/超时/Esc)
    void rebuildRecents();
    QWidget* buildQuickButton(const QString& iconId, const QString& text,
                              const QString& name);

    QVector<RecentItem> m_recents;
    QLabel*      m_statusLine     = nullptr;
    QWidget*     m_clipboardCard  = nullptr;
    QWidget*     m_recentHeader   = nullptr;
    QWidget*     m_recentHost     = nullptr;
    QVBoxLayout* m_recentLay      = nullptr;
    QTimer*      m_autoDismiss    = nullptr;
    QTimer*      m_latchExpire    = nullptr;   // 可重启(复核修正片2低:
                                               // 旧 singleShot 会误清新 latch)
    QPixmap      m_brandLogo;            // 头部扁平 Logo(按设备像素缩放缓存)
    QRect        m_lastTrayRect;         // latch 因果判定基准
    bool         m_suppressLatch  = false;
    bool         m_toggleLatch    = false;
};

}  // namespace janus::ui
