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

// F14 片2:托盘左键快捷面板。B11-03 起随主题:白 / 黑底圆角面板,头部金属品牌栏
// (徽标 + 名称 + 状态行),三格快捷(截图为主操作),剪贴板卡(打开 / 标注 / 另存为…),
// 最近打开,底栏 设置 | 退出。子件配色在全局 QSS 的 #trayFlyoutPanel 段。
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
        QString subtitle;   // 右侧时间:「今天 09:41」/「昨天」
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
    void screenshotLibraryRequested();
    void clipboardOpenRequested();   // 快速操作「剪贴板」与卡「打开」共用
    void clipboardAnnotateRequested();   // 卡「标注」:打开剪贴板图片后进标注
    void clipboardSaveAsRequested();     // 卡「另存为…」:打开剪贴板图片后另存为
    void recentActivated(const QString& path);
    void settingsRequested();
    void quitRequested();

protected:
    void keyPressEvent(QKeyEvent* e) override;   // Esc → suppress + hide
    void hideEvent(QHideEvent* e) override;      // 因果 latch 判定
    void showEvent(QShowEvent* e) override;      // 起自动收起计时
    void paintEvent(QPaintEvent*) override;      // 圆角表面 + 金属头 + 发丝描边
    void enterEvent(QEnterEvent* e) override;    // 交互中:重置自动收起

private:
    void hideSuppressed();      // 程序化隐藏统一入口(动作/超时/Esc)
    void rebuildRecents();
    void refreshTheme();        // 弹出前按当前主题重着色(徽标 / 图标 / 占位块 / 头部缓存)
    QWidget* buildQuickButton(const QString& iconId, const QString& text,
                              const QString& name, bool primary);

    QVector<RecentItem> m_recents;
    QLabel*      m_statusLine     = nullptr;
    QWidget*     m_clipboardCard  = nullptr;
    QWidget*     m_recentHeader   = nullptr;
    QWidget*     m_recentHost     = nullptr;
    QVBoxLayout* m_recentLay      = nullptr;
    QTimer*      m_autoDismiss    = nullptr;
    QTimer*      m_latchExpire    = nullptr;   // 可重启(复核修正片2低:
                                               // 旧 singleShot 会误清新 latch)
    QWidget*     m_header         = nullptr;   // 金属头占位(底色在 paintEvent 画)
    QLabel*      m_badge          = nullptr;
    QLabel*      m_clipThumb      = nullptr;
    QPixmap      m_headerCache;          // 金属头底色(尺寸 × DPR × 主题,换主题时清)
    qreal        m_themeDpr       = 0.0;
    bool         m_themeKnown     = false;
    bool         m_dark           = false;
    QRect        m_lastTrayRect;         // latch 因果判定基准
    bool         m_suppressLatch  = false;
    bool         m_toggleLatch    = false;
};

}  // namespace janus::ui
