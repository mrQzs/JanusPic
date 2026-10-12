#pragma once

#include "DualPageController.h"
#include "ImageLoadCoordinator.h"

#include <QImage>
#include <QPoint>
#include <QString>
#include <QStringList>
#include <QWidget>


class QTimer;
class QVariantAnimation;

namespace janus::core { class IImageSourceRegistry; }
namespace janus::base { class IConfigStore; }

namespace janus::ui {

// 双页模式阅读窗口：恒暗沉浸，左右页并排自绘，翻页 ±2，LTR/RTL，idle-hide chrome。
// 内部非导出类，仅 MainWindow 使用。配对/翻页/方向逻辑全在 DualPageController。
class DualPageWindow : public QWidget {
    Q_OBJECT
public:
    // A lower cache budget also permits small deterministic oversized-frame
    // fixtures; values above the existing 512 MiB ceiling are clamped.
    DualPageWindow(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                   int startIndex, janus::base::IConfigStore* config = nullptr,
                   QWidget* parent = nullptr, int decodedCacheBytes = 512 * 1024 * 1024);
    ~DualPageWindow() override;

    DualPageController* controllerForTest() const { return m_ctrl; }
    QImage decodePage(int page);          // open->readFrame(0)，按 page 有界缓存（公开供单测）
    bool isIdleForTest() const { return m_idle; }
    void forceIdleForTest() { m_idle = true; }         // 免等 idle 计时，直接置沉浸态（供单测）
    bool cachedForTest(int page) const;  // 解码缓存命中回读

    // 翻页热区：视觉左/右各 ~22% 宽的竖条；中间区域不翻页（让位 scrub/取图）。
    enum class NavZone { None, Left, Right };
    NavZone navZoneAt(QPoint pos) const;            // 命中哪个热区（纯几何，供单测）
    QRect scrubTrackRect() const;                   // 底部进度条轨道矩形
    bool isOnScrub(QPoint pos) const;               // 命中扩大的 scrub 命中域
    int pageFromScrubX(int x) const;                // scrub x → 目标页（方向感知，钳制）

    // 片3(S-DUAL):页框几何。设计 .page{aspect-ratio:0.69} 标准漫画开本——
    // 每页固定 0.69 宽高比,双页+细书脊缝整体居中;画布放不下时按宽反推高。
    struct SpreadGeometry {
        QRect left;     // 单页跨页时即整页 cell
        QRect right;    // 单页时为空
        QRect gutter;   // 书脊缝(双页时);单页时为空
    };
    SpreadGeometry spreadGeometry() const;          // 当前跨页在当前画布下的页框(供单测)

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void closeEvent(QCloseEvent*) override;

private:
    QRect canvasRect() const;
    void poke();                          // 重置 idle 计时
    void persist();                       // dir/coverAlone 回写 config
    void turnByReadingKey(bool forward);  // 方向感知翻页（forward=阅读“下一页”）
    void startTurnAnim();                 // 触发翻页过渡（缩放/淡入）
    // 复核修正(Codex 高/中):当前跨页两页解码只在 spread 变更时做一次,存成员强引用；
    // paint 不再解码(免每次重绘/翻页动画期同步 open()，且超缓存预算的大图不会被驱逐后反复重解码)。
    void refreshSpreadImages();
    void reportHeldImages();
    bool drawPage(QPainter& p, const QRect& cell, int page, const QImage& img, bool left, bool right);
    void drawCoverPlaceholder(QPainter& p, const QRect& cell);   // 片4:封面页无图版式
    void drawChrome(QPainter& p);         // 顶/底栏、scrub、提示（非 idle 时）
    void drawNavHint(QPainter& p);        // hover 热区的圆形 chevron

    janus::base::IConfigStore* m_config = nullptr;
    QStringList m_paths;
    DualPageController* m_ctrl = nullptr;
    ImageLoadCoordinator* m_loader = nullptr;
    QString m_leftPath, m_rightPath;
    ImageLoadCoordinator::FileVersion m_leftVersion, m_rightVersion;
    QImage m_leftImg;                     // 当前跨页 sp.left  页解码图（强引用，paint 直接用）
    QImage m_rightImg;                    // 当前跨页 sp.right 页解码图（单页时为空）
    QTimer* m_idleTimer = nullptr;
    QVariantAnimation* m_turnAnim = nullptr;
    bool m_idle = false;
    bool m_scrubbing = false;             // 正在拖动进度条
    double m_turnT = 1.0;                 // 翻页动画进度：1=静止，<1=过渡中
    QPoint m_mousePos{-1, -1};            // 末次鼠标位置（决定 hover 热区）
    QString m_title;
    quint64 m_generation = 0;
    int m_prefetchStep = 1;
    int m_lastSpreadIndex = -1;
    bool m_lastCoverAlone = true;
    bool m_closeWhenIdle = false;
};

}  // namespace janus::ui
