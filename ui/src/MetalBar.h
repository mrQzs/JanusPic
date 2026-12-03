#pragma once

#include "janus/uikit/ThemeTokens.h"

#include <QObject>
#include <QPixmap>
#include <QPointer>

class QPainter;
class QRectF;
class QWidget;

namespace janus::ui {

// 品牌色金属栏(B2-12 标题栏 / B3-10 状态栏),材质取自拉丝金属 Logo。
// QSS 只能铺单层渐变,叠不出「横向反光带 + 拉丝纹理 + 顶部受光 / 底部暗面 +
// 镜面高光 + 倒角 + 交界发丝线」,所以底色自绘;栏上前景(文字、菜单项洗色)
// 仍由全局 QSS 的 bar.* / status.* 给。
enum class MetalEdge { Bottom, Top };   // 交界发丝线在哪条边:标题栏底边、状态栏顶边

// 一次性画完整条金属栏(主题卡预览等小尺寸直接调用)。拉丝纹理按画布 DPR
// 生成设备像素级细纹,贴片缓存复用。
void paintMetalBar(QPainter& p, const QRectF& rect,
                   const janus::uikit::MetalBarPalette& pal, MetalEdge edge);

// 装到栏控件上(标题栏 QMenuBar / 状态栏):
// - 在控件自身绘制前贴金属底色。底色按「尺寸 × DPR × 色板」缓存成位图,
//   常态重绘只是一次 drawPixmap,只在缩放窗口、换主题、换屏 DPR 时重建。
// - 在栏外侧(交界一侧)投一条 pal.cast 渐变:绿白是品牌色调的柔和阴影,
//   红黑是品牌色微光。渐变条是父窗口里对鼠标透明的兄弟控件,随栏的几何与
//   显隐走,全屏隐藏栏时一并隐藏;只投在界面框架(工具栏、坞)上——交界另一侧
//   是画布时不投,画布舞台保持无彩、照片边缘不被染色。
// - 窗口失焦时在栏最上层叠 pal.inactive(子控件、菜单文字一并降低存在感;
//   叠层对鼠标透明,不影响点击与 NC 命中)。
class MetalBarDecor final : public QObject {
    Q_OBJECT
public:
    MetalBarDecor(QWidget* bar, MetalEdge edge,
                  const janus::uikit::MetalBarPalette& palette);

    void setPalette(const janus::uikit::MetalBarPalette& palette);
    const janus::uikit::MetalBarPalette& palette() const { return m_palette; }
    bool inactiveOverlayVisible() const;   // 测试用:失焦叠层是否在显示
    QWidget* castStrip() const { return m_cast; }   // 测试用:投影 / 光晕条
    int cacheBuilds() const { return m_cacheBuilds; }   // 测试用:底色缓存重建次数

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void syncOverlay();
    void syncCast();
    void queueCastSync();
    const QPixmap& background();

    QPointer<QWidget>            m_bar;
    QWidget*                     m_overlay = nullptr;
    QPointer<QWidget>            m_cast;
    MetalEdge                    m_edge;
    janus::uikit::MetalBarPalette m_palette;
    QPixmap                      m_cache;
    QSize                        m_cacheSize;          // 建缓存时的逻辑尺寸
    qreal                        m_cacheDpr = 0.0;     // 建缓存时的 DPR
    bool                         m_cacheDirty = true;
    bool                         m_castSyncQueued = false;
    int                          m_cacheBuilds = 0;
};

}  // namespace janus::ui
