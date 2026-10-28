#pragma once

#include "DualPageController.h"
#include "ImageLoadCoordinator.h"

#include "janus/plugin/ThemeTypes.h"

#include <QDateTime>
#include <QHash>
#include <QElapsedTimer>
#include <QImage>
#include <QPixmap>
#include <QPoint>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>


class QFrame;
class QLabel;
class QPushButton;
class QTimer;
class QVariantAnimation;

namespace janus::core { class IImageSourceRegistry; }
namespace janus::base { class IConfigStore; }

namespace janus::ui {

// 双页模式阅读窗口(B8-01/02/03):沉浸舞台随主题,左右页并排自绘,翻页 ±2,LTR/RTL,
// 单页 / 双页,idle-hide chrome。顶栏是真控件(读屏可用、测试按名查找),页面、拖动条、
// 翻页区与各页状态(加载中 / 无法显示)自绘。内部非导出类,仅 MainWindow 使用。
// 配对/翻页/方向逻辑全在 DualPageController。
class DualPageWindow : public QWidget {
    Q_OBJECT
public:
    // A lower cache budget also permits small deterministic oversized-frame
    // fixtures; values above the existing 512 MiB ceiling are clamped.
    DualPageWindow(janus::core::IImageSourceRegistry* sources, const QStringList& paths,
                   int startIndex, janus::base::IConfigStore* config = nullptr,
                   QWidget* parent = nullptr, int decodedCacheBytes = 512 * 1024 * 1024);
    ~DualPageWindow() override;

    void setThemeMode(janus::plugin::ThemeMode mode);
    // 书册来源(压缩包路径):标题 / 格式取它,关窗时按它记「上次读到」。空 = 普通文件夹。
    void setBookSource(const QString& archivePath);

    // B8-04 书册信息卡用:按压缩包记的上次阅读位置(页序从 0 起;page < 0 = 没有记录)。
    struct LastRead { int page = -1; QDateTime when; };
    static LastRead lastRead(janus::base::IConfigStore* config, const QString& archivePath);

    DualPageController* controllerForTest() const { return m_ctrl; }
    QImage decodePage(int page);          // open->readFrame(0)，按 page 有界缓存（公开供单测）
    bool isIdleForTest() const { return m_idle; }
    void forceIdleForTest() { m_idle = true; syncChrome(); }   // 免等 idle 计时，直接置沉浸态（供单测）
    bool cachedForTest(int page) const;  // 解码缓存命中回读
    bool pageFailedForTest(int page) const;
    // 无法显示页上的「重试」/「跳过此页」(widget 坐标;不在当前跨页或没失败 → 空)。
    QRect pageActionRectForTest(int page, bool retry) const;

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

    // B8-T1 连续长条:各页竖排、按列宽缩放、滚动阅读;只解码视口附近的页。
    bool continuousMode() const noexcept { return m_continuous; }
    void setContinuousMode(bool on);
    int  continuousPage() const;                    // 视口上 1/3 处那一页
    void scrollToPage(int page);                    // 该页顶贴顶栏下沿
    int  pageGap() const noexcept { return m_gap; }
    void setPageGap(int px);                        // 8..24 px,持久化
    QRect continuousPageRect(int page) const;       // widget 坐标(供单测)
    QRect continuousRetryRect(int page) const;      // 无法显示页上的「重试」;不是失败页 → 空

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void leaveEvent(QEvent*) override;
    void closeEvent(QCloseEvent*) override;

private:
    enum class PageState { Ready, Pending, Loading, Failed };
    struct ScaledPage { qint64 key = 0; QSize size; qreal dpr = 0; QPixmap pixmap; };

    void buildChrome();
    void applyTheme();
    void syncChrome();                    // 顶栏读数 / 按钮态 / 显隐跟随控制器与 idle
    void refreshTitle();
    void showImmersiveHint();
    void dismissImmersiveHint();
    QRect canvasRect() const;
    QRect scrubPillRect() const;
    void poke();                          // 重置 idle 计时
    void persist();                       // dir/coverAlone/singlePage 回写 config
    void rememberLastRead();
    void turnByReadingKey(bool forward);  // 方向感知翻页（forward=阅读“下一页”）
    void startTurnAnim();                 // 触发翻页过渡（缩放/淡入）
    // 复核修正(Codex 高/中):当前跨页两页解码只在 spread 变更时做一次,存成员强引用；
    // paint 不再解码(免每次重绘/翻页动画期同步 open()，且超缓存预算的大图不会被驱逐后反复重解码)。
    void refreshSpreadImages();
    void reportHeldImages();
    void updateLoadingTicker();
    PageState pageState(int page, const QImage& img) const;
    QString pagePath(int page) const;
    QRect cellOfPage(int page) const;     // 当前跨页里该页的页框(不在当前跨页 → 空)
    void failedButtonRects(const QRect& cell, QRect* retry, QRect* skip) const;
    QString spreadLabel(const Spread& sp) const;      // 「12–13」/「封面」/「7」
    bool drawPage(QPainter& p, const QRect& cell, int page, const QImage& img,
                  ScaledPage& cache, bool left, bool right);
    void drawCoverPlaceholder(QPainter& p, const QRect& cell);   // B8-03 新品牌封面
    void drawLoadingPage(QPainter& p, const QRect& cell, int page);
    void drawFailedPage(QPainter& p, const QRect& cell, int page);
    void drawScrub(QPainter& p);          // 底部拖动条 + 键位行
    void drawNavHint(QPainter& p);        // hover 热区的柔光 + 圆形 chevron + 去向
    void drawImmersiveExtras(QPainter& p);   // 沉浸态把手 / 唤回提示
    void paintContinuous(QPainter& p);
    void layoutContinuous();                 // 重算各页顶(列宽 / 间隙 / 页高变了),视口内容不跳
    void requestContinuousPages();           // 视口里的页优先解,前后几页预取,远处的放掉
    void scrollContinuousBy(qreal dy);
    int  columnWidth() const;

    janus::base::IConfigStore* m_config = nullptr;
    QStringList m_paths;
    DualPageController* m_ctrl = nullptr;
    ImageLoadCoordinator* m_loader = nullptr;
    QString m_leftPath, m_rightPath;
    ImageLoadCoordinator::FileVersion m_leftVersion, m_rightVersion;
    QImage m_leftImg;                     // 当前跨页 sp.left  页解码图（强引用，paint 直接用）
    QImage m_rightImg;                    // 当前跨页 sp.right 页解码图（单页时为空）
    ScaledPage m_leftScaled, m_rightScaled;   // 按页框缩好的位图(鼠标移动重绘不再重采样原图)
    QSet<QString> m_failed;               // 解码失败的页(重试前一直显示「无法显示」)
    mutable QHash<QString, qint64> m_pageBytes;   // 加载态读数用的文件大小(免每帧 stat)
    QElapsedTimer m_pendingClock;         // 当前跨页开始等解码的时刻(延时才显示加载态)
    QTimer* m_loadingTicker = nullptr;
    QTimer* m_idleTimer = nullptr;
    QTimer* m_wakeTipTimer = nullptr;
    QVariantAnimation* m_turnAnim = nullptr;
    janus::plugin::ThemeMode m_mode = janus::plugin::ThemeMode::Light;
    QColor m_accent, m_accentInk, m_coverInk;
    QPixmap m_logoSource;                 // 金属版 Logo(资源缺失时为空,封面 / 顶栏就不画)
    QPixmap m_coverLogo;                  // 按封面尺寸缩好的 Logo
    qreal m_logoDpr = 0;                  // 顶栏 Logo 按哪个 DPR 缩的(变了才重缩)

    QWidget* m_topBar = nullptr;
    QLabel* m_logo = nullptr;
    QLabel* m_titleLabel = nullptr;
    QPushButton* m_singleBtn = nullptr;
    QPushButton* m_doubleBtn = nullptr;
    QPushButton* m_contBtn = nullptr;         // B8-T1 连续
    QWidget* m_gapBox = nullptr;
    QLabel* m_gapValue = nullptr;
    QPushButton* m_dirBtn = nullptr;
    QLabel* m_dirIcon = nullptr;
    QLabel* m_dirText = nullptr;
    QPushButton* m_coverBtn = nullptr;
    QLabel* m_coverBox = nullptr;
    QPushButton* m_exitBtn = nullptr;
    QLabel* m_counter = nullptr;
    QFrame* m_hintCard = nullptr;

    bool m_idle = false;
    bool m_scrubbing = false;             // 正在拖动进度条
    bool m_wakeTipUsed = false;           // 「已唤回控件」每个窗口只提示一次
    double m_turnT = 1.0;                 // 翻页动画进度：1=静止，<1=过渡中
    QPoint m_mousePos{-1, -1};            // 末次鼠标位置（决定 hover 热区）
    QPoint m_wakeTipPos;
    QString m_title;
    QString m_bookPath;                   // 压缩包路径(空 = 文件夹)
    quint64 m_generation = 0;
    int m_prefetchStep = 1;
    int m_lastSpreadIndex = -1;
    bool m_lastCoverAlone = true;
    bool m_lastSingle = false;
    bool m_closeWhenIdle = false;

    // B8-T1 连续长条
    bool m_continuous = false;
    int m_gap = 8;
    qreal m_scroll = 0;                       // 长条顶到窗口顶的距离
    QVector<qreal> m_aspect;                  // 每页 高 / 宽;0 = 还没解出来(按已知页的均值估)
    QVector<qreal> m_tops;                    // 各页顶的长条坐标;末项 = 长条总高
    QHash<QString, int> m_pageOfPath;
    QHash<int, QImage> m_contImages;          // 视口附近已解出的页
    QHash<int, QPixmap> m_contScaled;         // 按当前列宽缩好的
    int m_contScaledWidth = 0;
    qreal m_contScaledDpr = 0;
    int m_contLastPage = -1;
    QTimer* m_contLayoutTimer = nullptr;      // 新页到达时合并重排(解码回调可能在 request 里同步到达)
    bool m_dragging = false;
    QPoint m_dragFrom;
    qreal m_dragScroll = 0;
};

}  // namespace janus::ui
