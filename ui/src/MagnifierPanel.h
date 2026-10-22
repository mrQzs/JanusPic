#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QPoint>
#include <QRect>
#include <QWidget>

class QAbstractButton;
class QHideEvent;
class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QWheelEvent;

namespace janus::ui {

class SegmentedControl;

// 片G1(F04/P22)画中画放大面板:常驻画布一角的深色玻璃小窗,放大显示鼠标所在区域
// 的细节(修图审片用)。仿 AerialOverlay——viewport 子控件,自身只做外壳/头部栏/采样
// 绘制,不感知主视图;ImageView 负责显隐、喂显示帧/聚焦点、定位。
// F04 片1(设计 #pip):玻璃外壳 + 头部栏(标题/倍率徽章/pin/dock/close)。整幅穿透
// 撤销:头部栏可点;loupe 视口区把鼠标事件转发回父件(悬停追踪不断)。
// 放大用 QPainter 反向采样(源区 → loupe 视口,最近邻),聚焦点恒落 loupe 中心。
class MagnifierPanel final : public QWidget {
    Q_OBJECT
public:
    explicit MagnifierPanel(QWidget* parent = nullptr);

    // 显示帧(已应用旋转/翻转、降 8 的显示像素,与 ImageView::mapToScene 同坐标空间)。
    // 空图 → 不可绘制态。尺寸变化(换图/旋转)或清空会自动解除 pin(坐标失义);
    // 同尺寸更新(动画换帧)保持 pin。
    void setSource(const QImage& shown);
    // Bounded original-resolution patch in full display coordinates. Empty
    // patch means pending pixels; it does not invalidate a pinned coordinate.
    void setSourceRegion(const QImage& shown, const QRect& region, QSize fullSize);
    // 聚焦的显示像素坐标(loupe 中心对应此像素);越界由采样自然裁剪。
    void setFocusPoint(QPoint centerInImage);
    void setZoom(int factor);                    // 放大倍数，钳 [2,16]，默认 4
    int  zoom() const noexcept { return m_zoom; }
    bool hasSource() const noexcept { return !m_fullSize.isEmpty(); }
    // pin(固定取样点):置位期间宿主不再更新聚焦点(读数/画面冻结)。
    void setPinned(bool on);
    bool isPinned() const noexcept { return m_pinned; }
    // F04 片2 读数行:源真值坐标+色(宿主经 viewportToSource 逆变换喂入,
    // XY 口径=源图真实像素,非显示坐标;设计 §6)。
    void setReadout(QPoint sourcePixel, const QColor& c);
    void clearReadout();
    // F04 片2 像素网格:1px 白 16%,间距=倍率(1 格=1 源像素);仅 zoom>=4
    // 显示(设计:only meaningful at >=4);默认开。
    void setPixelGridEnabled(bool on);
    bool pixelGridEnabled() const noexcept { return m_gridOn; }

    // B3-03:浮层强调色(P / G / 倍率选中填充、中心像素框)与填充上的深色字,随主题。
    void setAccent(const QColor& accent, const QColor& ink);
    // 停靠角(0 右上 / 1 右下 / 2 左下 / 3 左上):停靠钮里的实心小方块跟着画在那个角。
    void setDockCorner(int corner);
    // 采样框在显示图上的大小(loupe 尺寸 / 倍率),画布上的取样框按它画。
    QSize sampleSize() const;
    QPoint focusPoint() const noexcept { return m_center; }
    QPoint focusPointForTest() const noexcept { return m_center; }   // 片G1 聚焦点回读
    QRect  loupeRectForTest() const noexcept { return m_loupe; }     // 采样契约锚点
    bool   hasReadoutForTest() const noexcept { return m_readoutValid; }
    QPoint readoutPointForTest() const noexcept { return m_readoutSrc; }
    QString readoutHexForTest() const;   // 大写零填充 #RRGGBB(同状态栏口径)

signals:
    void closeRequested();      // 头部关闭钮(宿主据此取消勾选菜单动作)
    void pinnedChanged(bool pinned);
    void dockCycleRequested();  // F04 片3:停靠角循环(定位归宿主)
    void zoomChanged(int factor);   // F04 片3:倍率变化(状态栏镜像重发)

protected:
    void paintEvent(QPaintEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;
    void changeEvent(QEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void contextMenuEvent(QContextMenuEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    bool event(QEvent* e) override;

private:
    // 拖拽会话路由(片1复核高1):首键按下时按区域一次定界,整段拖拽
    // (跨区移动+释放)沿用同一路由——跨界不丢 release,画布不卡平移。
    enum class DragRoute { None, Forward, Self };

    void relayout();                       // 字体度量派生自然尺寸(1080p/4K 自适应)
    void computeGeometry();                // 按当前尺寸重算 loupe/按钮几何
    void stepZoomLadder(int dir);          // 终轮:相邻档单调步进(±1)
    void forwardCopyToParent(QMouseEvent* e);   // 完整契约复制转发(无条件)
    void routeMouse(QMouseEvent* e);       // 按会话/区域分发(转发或自留)

    QImage m_shown;              // 采样源(显示帧)
    QRect m_sourceRegion;
    QSize m_fullSize;
    QPoint m_center{0, 0};       // 聚焦显示像素
    int    m_zoom = 4;           // 默认档 4×(设计 defaultZoom)
    bool   m_pinned = false;
    bool   m_gridOn = false;     // 像素网格默认关(B3-03 props)
    QColor m_accent{0x52, 0xE4, 0xFC};
    QColor m_accentInk{0x06, 0x22, 0x2B};
    bool   m_readoutValid = false;
    QPoint m_readoutSrc{0, 0};   // 源真值像素坐标
    QColor m_readoutColor;
    QRect  m_loupe;              // loupe 视口(面板局部坐标)
    QRect  m_readoutRow;         // 读数行(loupe 之下)
    QRect  m_zoomRow;            // 倍率行(读数行之下)
    int    m_headerH = 0;        // 头部栏高
    DragRoute m_dragRoute = DragRoute::None;   // 进行中拖拽的会话路由
    DragRoute m_lastPressRoute = DragRoute::None;   // 末次按下路由(双击配对)
    DragRoute m_lastRightPressRoute = DragRoute::None;   // 右键按下路由(菜单晚到)
    QElapsedTimer m_rightRouteTimer;                     // 存底限时(2s 过期作废)
    quint64   m_lastPressTs = 0;                    // 末次按下时间戳
    Qt::MouseButton m_lastPressBtn = Qt::NoButton;  // 双击配对:同键
    QPoint    m_lastPressPos;                       // 双击配对:同近点
    int       m_wheelAccum = 0;        // 高精度滚轮角度余量(120=一档)
    int       m_wheelPixelAccum = 0;   // 触控板像素余量(48px=一档)
    int       m_lastWheelDir = 0;      // 方向记忆(跨两累加器,反向双清)
    QAbstractButton* m_pinBtn = nullptr;
    QAbstractButton* m_dockBtn = nullptr;
    QAbstractButton* m_closeBtn = nullptr;
    QAbstractButton* m_gridBtn = nullptr;
    SegmentedControl* m_zoomSeg = nullptr;     // 2×/4×/8× 档位
};

}  // namespace janus::ui
