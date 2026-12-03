#pragma once

#include "janus/uikit/ThemeTokens.h"

#include <QColor>
#include <QPoint>
#include <QStatusBar>
#include <QTimer>

class QFrame;
class QLabel;

namespace janus::ui {

// 定制状态栏(B3-10):品牌色金属栏(另一种品牌色,MetalBarDecor 自绘底色),
// 段顺序「消息区(弹性) │ 页 │ 帧 │ 画中画 │ 取色 │ 缩放」——按需出现,
// 缩放恒在最右并加粗,段间 1px 分隔。保留 QStatusBar::showMessage 左侧
// 瞬时消息,既有调用不受影响。
// 自适应:色板边长由字体度量(字高)派生,随 DPI/主题字号缩放,不写死像素。
class MetalBarDecor;
class JanusStatusBar final : public QStatusBar {
    Q_OBJECT
public:
    explicit JanusStatusBar(QWidget* parent = nullptr);

    // 金属栏材质(随主题):底色、段分隔、色块描边都取自它。
    void setMetalPalette(const janus::uikit::MetalBarPalette& palette);
    const janus::uikit::MetalBarPalette& metalPalette() const;

    // 消息区(B3-10):常驻信息行 / 临时消息(✓ 加粗,约 2 秒后换回信息行)/ 常驻警告(⚠ 加粗,
    // 到问题解决)。别处直接 showMessage 的定时消息到期、菜单悬停提示离开后,自动换回
    // 该显示的那一行(以前会空着直到下次刷新)。消息放不下时末尾省略。
    void setInfoLine(const QString& text);
    QString infoLine() const { return m_info; }
    void flash(const QString& text, int ms = 2000);
    void setWarning(const QString& text);   // 空串清除
    QString warning() const { return m_warning; }
    // B2-10 后台任务进度行(批量处理在跑时):盖过信息行,让位给临时消息与警告;空串清除。
    void setTaskLine(const QString& text);
    QString taskLine() const { return m_task; }

    // 取色读数:色块 + 「#RRGGBB · RGB r,g,b」(B3-10 第 07 行)。
    void setReadout(QPoint imagePos, QColor color);
    void clearReadout();
    void setZoomPercent(double pct);        // 不足 20% 时保留一位小数(12.5%)
    void setCameraInfo(const QString& text);   // 「相机 · 日期」常驻组(空则隐藏)
    void clearZoom();              // 无打开文档时清空缩放%标签(避免残留旧值)
    // T8.2:多页「页 x/N」段——total<=1 隐藏(单页/无文档不占位)。
    void setPageInfo(int page1Based, int total);
    void clearPage();
    // B8-05 单张长图「位置 23%」段(可见区上沿 / 图高);非长图 clearPosition 隐藏。
    void setPositionInfo(int percent);
    void clearPosition();
    // F18 片4:动图「帧 x / N」段(设计 状态栏帧计数);total≤0=未知只显
    // 帧号,非动画 clearFrame 隐藏。
    // playing:1 播放中 / 0 已暂停 / -1 不写状态。
    void setFrameInfo(int frame1Based, int total, int playing = -1);
    void clearFrame();
    // B3-05 对比段「对比：竖向分屏」;退出对比 clearCompare 隐藏。
    void setCompareInfo(const QString& text);
    void clearCompare();
    // 画中画段「画中画 4× · x, y」,固定取样点时追加「· 已固定」;关面板 clearMagnifier 隐藏。
    void setMagnifierInfo(int zoomFactor, QPoint sourcePixel, const QColor& c,
                          bool pinned = false);
    void clearMagnifier();
    // B3-T1: 只读显示色彩与 HDR 状态段(sRGB / ICC: ... / HDR (PQ) → SDR)。
    void setColorInfo(const QString& text, const QString& tooltip = {});
    void clearColorInfo();
    QString colorInfoText() const;

    // 测试访问器。
    QString readoutText() const;
    QColor  swatchColor() const { return m_swatchColor; }
    QString zoomText()    const;
    QString pageText()    const;   // T8.2:页段文本(隐藏时空串)
    QString positionText() const;  // B8-05:位置段文本(隐藏时空串)
    QString frameText()   const;   // F18 片4:帧段文本(隐藏时空串)
    QString magnifierText() const; // F04 片2:画中画段文本(隐藏时空串)
    QColor  magnifierSwatchColor() const { return m_magSwatchColor; }   // 终轮低4
    int     swatchSide()  const;   // 当前色板边长(像素),验证随字体自适应

    QString compareText() const;   // B3-05:对比段文本(隐藏时空串)

protected:
    void changeEvent(QEvent* e) override;   // 字体变化时重算色板尺寸
    void paintEvent(QPaintEvent* e) override;   // 消息区:图标 + 加粗 + 末尾省略

private:
    void relayoutSwatch();                  // 由字体度量重算色板边长 + 圆角
    void relayoutMagSwatch();               // F04:画中画色块同上(字体变化共用)
    QString persistentText() const;         // 临时消息 > 警告 > 信息行
    void showPersistent();

    QString m_info;
    QString m_flash;
    QString m_warning;
    QString m_task;
    QTimer  m_flashTimer;
    bool    m_restoring = false;
    QLabel* m_compare = nullptr;   // B3-05 对比段

    QLabel* m_camera  = nullptr;   // 「相机 · 日期」常驻组
    QLabel* m_page    = nullptr;   // T8.2:「页 x/N」段(多页才可见)
    QLabel* m_position = nullptr;  // B8-05:「位置 x%」段(长图才可见)
    QLabel* m_frame   = nullptr;   // F18 片4:「帧 x / N」段(动画才可见)
    QLabel* m_magnifier = nullptr; // F04 片2:画中画镜像段(面板开着才可见)
    QLabel* m_magSwatch = nullptr; // 终轮低4:画中画采样色小块
    QColor  m_magSwatchColor;
    QFrame* m_magSeg  = nullptr;   // 画中画段(色块 + 文本)
    QFrame* m_readoutSeg = nullptr; // 取色段(色块 + 等宽读数)
    QLabel* m_colorInfo  = nullptr; // B3-T1 只读色彩/HDR 段
    QLabel* m_zoom    = nullptr;
    QLabel* m_swatch  = nullptr;
    QLabel* m_mono    = nullptr;
    QColor  m_swatchColor;
    MetalBarDecor* m_decor = nullptr;
};

}  // namespace janus::ui
