#pragma once

#include <QColor>
#include <QPoint>
#include <QStatusBar>

class QLabel;

namespace janus::ui {

// 定制状态栏:右侧常驻「缩放% · 分隔 · 色板+等宽坐标/颜色读出」分组,对齐设计稿。
// 保留 QStatusBar::showMessage 左侧瞬时消息,既有调用不受影响。
// 自适应:色板边长由字体度量(字高)派生,随 DPI/主题字号缩放,不写死像素。
class JanusStatusBar final : public QStatusBar {
    Q_OBJECT
public:
    explicit JanusStatusBar(QWidget* parent = nullptr);

    // 实时坐标/颜色读出:swatch 取色,mono 文本形如 "x,y · #RRGGBB · rgb(r,g,b)"。
    void setReadout(QPoint imagePos, QColor color);
    void clearReadout();
    void setZoomPercent(int pct);
    void setCameraInfo(const QString& text);   // 「相机 · 日期」常驻组(空则隐藏)
    void clearZoom();              // 无打开文档时清空缩放%标签(避免残留旧值)
    // T8.2:多页「页 x/N」段——total<=1 隐藏(单页/无文档不占位)。
    void setPageInfo(int page1Based, int total);
    void clearPage();
    // F18 片4:动图「帧 x / N」段(设计 状态栏帧计数);total≤0=未知只显
    // 帧号,非动画 clearFrame 隐藏。
    void setFrameInfo(int frame1Based, int total);
    void clearFrame();
    // F04 片2:画中画镜像段「画中画 4× · x,y · #HEX」;关面板 clearMagnifier 隐藏。
    void setMagnifierInfo(int zoomFactor, QPoint sourcePixel, const QColor& c);
    void clearMagnifier();

    // 测试访问器。
    QString readoutText() const;
    QColor  swatchColor() const { return m_swatchColor; }
    QString zoomText()    const;
    QString pageText()    const;   // T8.2:页段文本(隐藏时空串)
    QString frameText()   const;   // F18 片4:帧段文本(隐藏时空串)
    QString magnifierText() const; // F04 片2:画中画段文本(隐藏时空串)
    QColor  magnifierSwatchColor() const { return m_magSwatchColor; }   // 终轮低4
    int     swatchSide()  const;   // 当前色板边长(像素),验证随字体自适应

protected:
    void changeEvent(QEvent* e) override;   // 字体变化时重算色板尺寸

private:
    void relayoutSwatch();                  // 由字体度量重算色板边长 + 圆角
    void relayoutMagSwatch();               // F04:画中画色块同上(字体变化共用)

    QLabel* m_camera  = nullptr;   // 「相机 · 日期」常驻组
    QLabel* m_page    = nullptr;   // T8.2:「页 x/N」段(多页才可见)
    QLabel* m_frame   = nullptr;   // F18 片4:「帧 x / N」段(动画才可见)
    QLabel* m_magnifier = nullptr; // F04 片2:画中画镜像段(面板开着才可见)
    QLabel* m_magSwatch = nullptr; // 终轮低4:画中画采样色小块
    QColor  m_magSwatchColor;
    QLabel* m_zoom    = nullptr;
    QLabel* m_swatch  = nullptr;
    QLabel* m_mono    = nullptr;
    QColor  m_swatchColor;
};

}  // namespace janus::ui
