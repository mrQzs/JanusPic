#pragma once

#include "DualPageController.h"

#include <QCache>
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
    DualPageWindow(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                   int startIndex, janus::base::IConfigStore* config = nullptr,
                   QWidget* parent = nullptr);

    DualPageController* controllerForTest() const { return m_ctrl; }
    QImage decodePage(int page);          // open->readFrame(0)，按 page 有界缓存（公开供单测）
    bool isIdleForTest() const { return m_idle; }

    // 翻页热区：视觉左/右各 ~22% 宽的竖条；中间区域不翻页（让位 scrub/取图）。
    enum class NavZone { None, Left, Right };
    NavZone navZoneAt(QPoint pos) const;            // 命中哪个热区（纯几何，供单测）
    QRect scrubTrackRect() const;                   // 底部进度条轨道矩形
    bool isOnScrub(QPoint pos) const;               // 命中扩大的 scrub 命中域
    int pageFromScrubX(int x) const;                // scrub x → 目标页（方向感知，钳制）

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
    void drawPage(QPainter& p, const QRect& cell, int page, bool left, bool right);
    void drawChrome(QPainter& p);         // 顶/底栏、scrub、提示（非 idle 时）
    void drawNavHint(QPainter& p);        // hover 热区的圆形 chevron

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    janus::base::IConfigStore* m_config = nullptr;
    QStringList m_paths;
    DualPageController* m_ctrl = nullptr;
    QCache<int, QImage> m_decoded;        // page -> 解码图（按字节有界 LRU）
    QTimer* m_idleTimer = nullptr;
    QVariantAnimation* m_turnAnim = nullptr;
    bool m_idle = false;
    bool m_scrubbing = false;             // 正在拖动进度条
    double m_turnT = 1.0;                 // 翻页动画进度：1=静止，<1=过渡中
    QPoint m_mousePos{-1, -1};            // 末次鼠标位置（决定 hover 热区）
    QString m_title;
};

}  // namespace janus::ui
