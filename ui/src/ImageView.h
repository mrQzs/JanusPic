#pragma once

#include "janus/core/ApngDecoder.h"
#include "janus/core/DisplayColor.h"
#include "janus/core/ExrDisplay.h"
#include "janus/core/IPyramidViewer.h"
#include "janus/core/IImagePyramid.h"
#include "janus/base/PerfTrace.h"
#include "janus/ui/janus_ui_export.h"   // F35:类导出(组件测试直构,
                                         // TrayController 先例)

#include "GestureRecognizer.h"   // F35 片5:值成员(增量识别)
#include "ImageCompareRenderer.h"
#include "ImageCropController.h"

#include <QGraphicsView>
#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

class QColor;
class QGraphicsScene;
class QGraphicsPixmapItem;
class QImage;
class QKeyEvent;
class QLabel;
class QMouseEvent;
class QMovie;
class QPoint;
class QResizeEvent;
class QWheelEvent;

namespace janus::plugin { class IThemeService; }
namespace janus::core { class ExactImageBacking; class ExactImageBackingProof; }

namespace janus::ui {

class AerialOverlay;
class AnimPlaybackController;
class FrameSequencePlayer;
class GestureOverlay;
class MagnifierPanel;
class PyramidRenderer;
class RhiResidencyWidget;

// 看图画布：QGraphicsView + 单个 pixmap item。滚轮指针锚定缩放、拖拽平移。
class JANUS_UI_API ImageView final : public QGraphicsView,
                                     public janus::core::IPyramidViewer {
    Q_OBJECT
public:
    // 片8:viewportWidget 非空时作为视口注入(GPU 画布 = QOpenGLWidget,
    // 由调用方构建,本类不背 GL 依赖)。必须经构造注入——视口子部件
    // (占位/鸟瞰/放大镜)在构造期挂在 viewport() 上,运行时换视口会悬空。
    explicit ImageView(QWidget* parent = nullptr, QWidget* viewportWidget = nullptr);
    ~ImageView() override;

    // Windows D3D11 canvas is opt-in at startup. QGraphicsView retains the
    // interaction/scene geometry and all ordinary viewport overlays.
    static bool rhiCanvasSupported();
    void setRhiCanvasEnabled(bool enabled);
    bool rhiCanvasEnabled() const noexcept { return m_rhiEnabled; }
    void setRhiColorPipelineEnabled(bool enabled);
    bool rhiColorPipelineEnabled() const noexcept { return m_rhiColorPipeline; }
    bool rhiCanvasActive() const noexcept { return m_rhiCandidate && m_rhiPresented; }
    bool rasterPixmapAllocatedForTest() const;
    // Capture before a backing worker starts. Ordinary source installations
    // advance this identity; storage replacement preserves it and the view.
    quint64 sourcePresentationToken() const noexcept { return m_animInstallGen; }
    // GUI-thread commit of a worker proof and compact, un-oriented preview.
    // Empty preview reuses an existing pyramid preview; static sources require
    // the worker's preview. Never scales a full source or retains proof/source.
    // presentationToken must be nonzero and greater than previous accepted
    // tokens. Hidden/animated/partial sources and overlapping requests fail.
    bool tryReplaceSourceWithExactBacking(const janus::core::ExactImageBackingProof& proof,
        const QImage& boundedPreview, quint64 expectedSourceToken, quint64 presentationToken);
    // Retry the presentation barrier after hiding; accepts only the backing
    // owner already validated/installed in this view, without a source lease.
    bool requestExactBackingPresentation(std::shared_ptr<const janus::core::ExactImageBacking> backing,
        quint64 expectedSourceToken, quint64 presentationToken);
    // Cancels only this pending barrier. The verified provider remains usable;
    // a later token may retry without recovering the old CPU image.
    void cancelExactBackingPresentation(quint64 presentationToken);

    // 注入主题服务：画布舞台底色随主题（Stage）、占位文字随 TextFaint。
    // 不接管所有权；nullptr 时回退恒深兜底色。运行时切主题经 changeEvent 自动重读。
    void setThemeService(janus::plugin::IThemeService* theme);

    void setImage(const QImage& img, bool fullResolution = true,
                  std::optional<bool> knownHasAlpha = std::nullopt);   // 替换当前图，按默认模式（大于视口->适应，否则 1:1）
    void setFloatPreviewOptions(const janus::core::FloatPreviewOptions& options,
                                bool rerender = true);
    janus::core::FloatPreviewOptions floatPreviewOptions() const noexcept { return m_floatPreview; }
    void setDisplayColorProfile(const janus::core::DisplayProfileInfo& profile);
    const janus::core::DisplayProfileInfo& displayColorProfile() const noexcept { return m_displayProfile; }
    void setDisplayColorSettings(const janus::core::DisplayColorSettings& settings);
    janus::core::DisplayColorSettings displayColorSettings() const noexcept { return m_displayColorSettings; }
    void setPerfContextForDiagnostics(base::PerfContext context);
    void setPyramidImage(const QImage& proxy,
                         std::shared_ptr<const janus::core::IImagePyramid> provider,
                         std::optional<bool> knownHasAlpha = std::nullopt);
    bool hasPyramid() const noexcept { return bool(m_pyramid); }
    bool magnifierPinned() const;     // B3-03 状态栏「· 已固定」
    void setMovie(QMovie* movie, std::optional<bool> knownFirstFrameAlpha = std::nullopt);       // 接管动画 GIF/WebP，nullptr 等同 clearImage()
    // F18 片3b:接管 APNG 帧序列(FrameSequencePlayer 驱动),invalid 等同
    // clearImage()。与 setImage/setMovie 互斥(任一入口停并析构旧播放体)。
    void setFrameSequence(janus::core::ApngResult seq);
    // F18 HUD 片1:统一播放控制(双通道适配;无动画/静态时为 nullptr)。
    // 适配器随播放体同生共死——消费方不得缓存跨换图,靠 animationChanged
    // 收敛重取。
    AnimPlaybackController* animPlayback() const { return m_animCtrl; }
    QImage orientedImage() const;   // 当前帧应用显示朝向（旋转/翻转）后的像素
    QImage currentSourceImage() const noexcept { return m_source; }   // 当前帧（含动画当前帧）
    QImage displayedImage() const;   // 当前显示图（非金字塔 RHI / pixmap item，无则空）
    QImage displayedImageForTest() const;   // 16d:显示 pixmap 回读（高位深应已降 8）
    QImage compareBeforeDisplayForTest() const { return m_compare.beforeDisplay(); }   // 片F5:before 显示缓存回读
    // R1/T1.1:最近一次 QPixmap::fromImage 耗时(ms,-1=尚未发生)。观测数据,
    // 供「premul 预转换」立项决策(设计 R1:>16ms 才考虑),无行为分支。
    // 存储在 ImageView.cpp(非 inline)——头内 inline static 会在 janus-ui.dll
    // 与直编 ImageView.cpp 的测试目标间各持一份,跨界读取恒 -1(Codex 复核中级)。
    static qint64 lastFromImageMsForTest();
    void clearImage();
    void setPlaceholder(const QString& text);   // 显示居中提示（如”加载中…”），清空当前图

    // 鸟瞰图浮层：默认启用；不可见时不画，但仍生成缩略数据（按规格 §6 简化）。
    void setOverlayEnabled(bool on);
    bool overlayEnabled() const noexcept { return m_overlayEnabled; }

    // 片G1(F04/P22)画中画放大面板：常驻画布一角,放大显示鼠标所在区域。激活时开启视口
    // 悬停追踪,mouseMove 把光标下显示像素喂给面板。默认 4x。
    void setMagnifierEnabled(bool on);
    bool magnifierEnabled() const noexcept { return m_magnifierEnabled; }
    // F04 片3:面板停靠左上时信息 HUD 让位(宿主 updateHud 查询)。
    bool magnifierOccupiesTopLeft() const noexcept {
        return m_magnifierEnabled && m_magnifierCorner == 3;
    }
    int magnifierDockCornerForTest() const noexcept { return m_magnifierCorner; }

    // IPyramidViewer
    QSize   imageSize() const noexcept override;
    qreal   zoom()      const noexcept override;
    void    setZoom(qreal factor)       override;
    QPointF center()    const noexcept  override;
    void    setCenter(QPointF pt)       override;

    // 滚轮行为（设计稿 P25 常规）：true=滚轮切换图片（发信号由宿主导航），
    // false=滚轮缩放画布。Ctrl+滚轮恒为缩放。
    void setWheelNavigatesImages(bool on) { m_wheelNavigates = on; }
    bool wheelNavigatesImages() const noexcept { return m_wheelNavigates; }

    // S-SETTINGS 片2(设计 外观·画布):含 Alpha 图在图像矩形内垫棋盘格,
    // 透明区可辨(默认关)。仅显示层,不改源像素;不含 Alpha 的图无变化。
    void setCheckerboardEnabled(bool on);
    bool checkerboardEnabled() const noexcept { return m_checkerboard; }
    // 复核修正(中5)测试回读:当前帧是否会垫格(开关 ∧ 源实测含透明)。
    // 不透明 ARGB32(WIC 正规化产物)必须为 false——被图盖住的垫格是纯浪费。
    bool checkerboardActiveForTest() const noexcept {
        return m_checkerboard && m_itemHasAlpha;
    }

    // P13 视图锁定：切换图片（setImage/setMovie）时保持视图状态，不再每张重置。
    // lockZoom：保持显示模式——Fit 各图自适应、Actual 恒 1:1、Free 保持数值倍率；
    // lockPan：锁定生效时视口中心按相对比例映射到新图（关闭则新图居中）。
    // 首图或 clearImage 后无前态，仍走默认策略（大图→适应，小图→1:1）。
    void setLockZoom(bool on) { m_lockZoom = on; }
    bool lockZoom() const noexcept { return m_lockZoom; }
    void setLockPan(bool on) { m_lockPan = on; }
    bool lockPan() const noexcept { return m_lockPan; }

    // P13c 小图放大:默认策略下把小于视口的图也放大到适应窗口(默认关=1:1)。
    // 仅影响无锁定前态时的默认选择;锁定生效时按锁定语义走。
    void setUpscaleSmallFit(bool on) { m_upscaleSmallFit = on; }
    bool upscaleSmallFit() const noexcept { return m_upscaleSmallFit; }

    // P13 加载过渡专用:清屏(避免慢解码期间旧像素透出)但暂存视图前态,
    // 供随后的 setImage/setMovie 按锁定策略沿用(仅消费一次)。
    // 普通 clearImage()(关文档语义)会连同前态一起丢弃。
    void clearImageForReload();

    // P13d 每图视图状态记忆(会话级,LRU 上限 kViewMemoryCap):宿主在换图前
    // rememberViewState(路径),回看打开后 restoreViewState(路径) 还原缩放/
    // 平移比例/朝向,有记录并施加返回 true。空视图的 remember 是 no-op(不覆盖
    // 旧记录)。关闭开关即清空全部记录,关闭期间两者均为 no-op。
    void setViewMemoryEnabled(bool on);
    bool viewMemoryEnabled() const noexcept { return m_viewMemoryEnabled; }
    void rememberViewState(const QString& key);
    bool restoreViewState(const QString& key);
    // R1 终审:帧替换包夹(独立于 perImageView 开关,ensure-full 专用)。
    void captureReplaceState();
    void restoreReplaceState();

    // 显示级朝向（旋转/翻转）：作用于显示，不改源图像。
    int  rotation()  const noexcept { return m_rotation; }   // 0/90/180/270
    bool flippedH()  const noexcept { return m_flipH; }
    bool flippedV()  const noexcept { return m_flipV; }
    void setOrientation(int rotation, bool flipH, bool flipV);   // 会话恢复用

    // 片F5(P24) Before/After 对比滑块：把「原图(before)」按竖直分界线叠在当前显示帧
    // (after)左半，拖动分界揭示。before 传源空间原帧(撤销栈基态);显示按当前朝向缓存
    // 对齐、随缩放/平移联动(drawForeground 在场景坐标绘)。宿主(MainWindow)据编辑历史
    // 启停并喂入基态；关文档(clearImage)自动清态,换帧/撤销重做(setImage)保持态不变。
    void setCompareBefore(const QImage& beforeSource);   // 源空间原图；null 清除并重建缓存
    void setCompareEnabled(bool on);
    bool compareEnabled() const noexcept { return m_compare.enabled(); }
    // 真正可绘：已启用 且 有 before 且 有当前帧。
    bool compareActive()  const noexcept;
    void setCompareSplit(int percent);                   // 钳 [0,100]，默认 50
    int  compareSplit()   const noexcept { return m_compare.split(); }

    // 片F6a:对比样式与分界方向 + 淡入淡出。
    // Split=硬分界(拖动分界揭示)；Fade=整幅按不透明度混合 before/after。
    // 方向仅 Split 有效：Vertical=竖直分界(左原图/右结果)、Horizontal=水平分界(上原图/下结果)。
    enum class CompareStyle { Split, Fade };
    enum class CompareAxis  { Vertical, Horizontal };
    void setCompareStyle(CompareStyle s);
    CompareStyle compareStyle() const noexcept { return static_cast<CompareStyle>(m_compare.style()); }
    void setCompareAxis(CompareAxis a);
    CompareAxis  compareAxis()  const noexcept { return static_cast<CompareAxis>(m_compare.axis()); }
    void setCompareFade(int percent);                    // before 不透明度 [0,100]，默认 50
    int  compareFade()  const noexcept { return m_compare.fade(); }

    // B8-05 单张长图(高 ≥ 3 倍宽且 ≥ 1600 px):默认适应宽度,滚轮上下平移。
    bool isLongImage() const;
    enum class FitKind { Window, Width, Actual, Free };
    FitKind fitKind() const noexcept;
    qreal verticalPosition() const;   // 可见区上沿 / 图高(0..1),状态栏「位置」与鸟瞰读数用

public slots:
    void fitToWindow();   // 模式 -> Fit
    // 适应宽度(窄图不放大,除非开了小图放大),从顶端开始;窗口变宽时保持看到的位置。
    void fitToWidth();
    void actualSize();    // 模式 -> Actual（1:1）
    void zoomIn();        // 模式 -> Free
    void zoomOut();
    void rotateLeft();        // 逆时针 90°
    void rotateRight();       // 顺时针 90°
    void flipHorizontal();    // 水平翻转
    void flipVertical();      // 垂直翻转
    void resetOrientation();  // 复位为 0°、未翻转

    // P05 颜色拾取器：激活后光标变十字，移动时实时发出像素颜色，点击时发出 colorPicked。
    void setColorPickerMode(bool on);
    bool colorPickerMode() const noexcept { return m_pickerMode; }

    // P11 切片 3：交互式矩形裁剪圈选。激活后左键拖拽 QRubberBand；
    // aspectRatio>0 锁定屏幕纵横比（w/h）。松开发出 cropSelected（源图坐标，
    // 已按显示朝向逆变换），Esc 取消发出 cropCanceled。无图时调用无效。
    void beginCropSelection(double aspectRatio);
    // B6-06:下一次圈选的顶部提示(动作、说明、图标)与选框样式(0 裁剪:压暗框外、
    // 白框;1 标记:强调色框;2 标注:红框)。圈选结束后清空,回到通用提示。
    void setCropHint(const QString& action, const QString& hint, const QPixmap& icon,
                     int style);
    void cancelCropSelection();
    bool cropSelectionActive() const noexcept { return m_crop.isActive(); }

signals:
    void exactSourcePresented(quint64 presentationToken);
    void exactSourceReplacementCanceled(quint64 presentationToken);
    // Presentation delivers animation frames to the editor model; static pixels
    // flow in the opposite direction, from EditorSession to this view.
    void animationFrameChanged(const QImage& frame);
    void gestureTriggered(const QString& actionId);   // F35:动作 id(目录键)
    void zoomChanged(qreal factor);
    // F18 HUD 片1:播放体装/卸(playbar 显隐与控制器重取的唯一收敛点)。
    void animationChanged();
    // F04 片1:画中画面板头部关闭钮(宿主据此取消勾选 actMagnifierPanel)。
    void magnifierCloseRequested();
    // F04 片2:读数变化(宿主镜像到状态栏;valid=false 表示无读数须清段)。
    void magnifierReadoutChanged(bool valid, int zoomFactor,
                                 QPoint sourcePixel, QColor color);
    // F04 片3:停靠角变化(0=右上 1=右下 2=左下 3=左上;宿主重算 HUD 让位)。
    void magnifierDockChanged(int corner);
    // 片F6b:对比态/参数变化（开关、拖动改 split、样式/方向/不透明度切换）→ 悬浮控制条同步。
    void compareChanged();
    // 鼠标在图像上移动/悬停时持续发出（取色模式激活时）
    // viewPos:产生事件的视口坐标(取色浮层定位用;旧双参槽仍可连接)。
    void colorHovered(QColor color, QPoint imagePos, QPoint viewPos = QPoint());
    // 鼠标左键点击时发出（取色模式激活时）
    void colorPicked(QColor color, QPoint imagePos);
    // P11：裁剪圈选完成（源图像素坐标，已钳制到图内）/ 取消
    void cropSelected(QRect imageRect);
    void cropCanceled();
    // 滚轮切换图片模式：+1=下一张，-1=上一张（宿主接管导航）。
    void wheelNavigateRequested(int step);
    void viewMoved();                  // 平移 / 滚动后(长图位置读数跟着变)

public:   // 结束上方 slots 段:std::function 参数不能进 moc 元数据
    // ---- F35 片5:鼠标手势(设计 §2-T3/T6) ----
    // 触发键命中时四类鼠标事件全拥有(不调基类,scene 配对契约);达 8px
    // 静态阈值才进手势态(轨迹/HUD 起);release 匹配 → gestureTriggered
    // (派发/快照校验在 MainWindow 侧);右键手势后一次性吃 ContextMenu。
    void setGestureConfig(bool enabled, Qt::MouseButton trigger, int minSegPx);
    void setGestureMapLookup(std::function<QString(const QString&)> lookup);
    void setGestureActionTitleLookup(
        std::function<QString(const QString&)> titles);   // HUD 动作名
    void setGestureBottomInset(int px);   // 全屏/播放条让位(真实几何)
    // 取消:清态不派发不置旗(UngrabMouse/WindowDeactivate/Hide/换图,§6-6)。
    void cancelGesture();
    // 派发集成缝(非全真事件链;真实链单独用例保真,设计 §5)。
    Q_INVOKABLE void simulateGestureForTest(const QVector<QPoint>& pts);

protected:
    bool event(QEvent* e)                  override;
    bool viewportEvent(QEvent* e)          override;   // F35:吃 ContextMenu/取消挂点
    void mousePressEvent(QMouseEvent* e)   override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;   // F35:所有权完整(二审中4)
    void mouseMoveEvent(QMouseEvent* e)    override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e)       override;
    void wheelEvent(QWheelEvent* e)        override;
    void resizeEvent(QResizeEvent* e)      override;
    void scrollContentsBy(int dx, int dy)  override;
    void changeEvent(QEvent* e)            override;   // 主题切换（StyleChange/PaletteChange）重读
    void drawBackground(QPainter* p, const QRectF& rect) override;   // 片2:Alpha 图棋盘格垫底
    void drawForeground(QPainter* p, const QRectF& rect) override;   // 片F5:对比叠加 + 抓手
    void paintEvent(QPaintEvent* event) override;

private:
    void cancelExactPresentation();
    void queueExactPresentation(bool gpu);
    bool beginExactPresentation(quint64 expectedSourceToken, quint64 presentationToken);
    std::shared_ptr<const janus::core::ExactImageBacking> m_exactBacking;
    quint64 m_exactPendingToken = 0, m_exactLastToken = 0;
    quint64 m_exactSourceToken = 0, m_exactRendererGeneration = 0;
    bool m_exactAckQueued = false, m_exactRasterPainted = false;
    bool canUseRhiCanvas() const;
    void installPyramidImage(const QImage& proxy,
                             std::shared_ptr<const janus::core::IImagePyramid> provider,
                             bool fullResolution,
                             std::optional<bool> knownHasAlpha = std::nullopt);
    void syncRhiCanvas();
    void installRhiSource();
    void clearRhiSource();
    void fallBackFromRhi(const QString& reason);
    void recordTargetPaint();
    struct CheckerStyle { QColor first; QColor second; int side = 0; };
    CheckerStyle checkerStyle() const;
    RhiResidencyWidget* m_rhiCanvas = nullptr;
    QTimer* m_rhiPresentTimer = nullptr;
    QWidget* m_tilePill = nullptr;        // B3-02 细节瓦片加载进度胶囊
    QWidget* m_sampleMarker = nullptr;    // B3-03 画布上的取样框 / 图钉
    QTimer*  m_tilePillTimer = nullptr;   // 节流刷新(绘制里只比对计数)
    int      m_tileReadyShown = 0;
    int      m_tileTotalShown = 0;
    bool m_rhiEnabled = false;
    bool m_rhiColorPipeline = false;
    bool m_rhiFailed = false;
    bool m_rhiCandidate = false;
    bool m_rhiPresented = false;
    bool m_fullResolution = true;
    mutable bool m_displayBaseDeferred = false;
    void ensureCpuDisplayBase() const;
    qint64 m_rhiSourceKey = 0;
    quint64 m_rhiExpectedGeneration = 0;
    quint64 m_rhiSubmittedRevision = 0;
    QSize sourceSize() const;
    QTransform sourceToDisplay(QSize sourceSize) const;
    QPoint displayToSource(QPoint point) const;
    void clearPyramid();
    void refreshPyramidGeometry();
    void refreshPyramidSamples();
    void requestPyramidHover(QPoint viewportPoint, bool click);
    void paintPyramid(QPainter* painter, PyramidRenderer* renderer, const QRectF& visible);
    qreal minimumScale() const;
    std::shared_ptr<const janus::core::IImagePyramid> m_pyramid;
    PyramidRenderer* m_renderer = nullptr;
    QImage m_pyramidPreview;
    QSize m_displaySize{0, 0};
    QPoint m_pendingPick{-1, -1};
    QPoint m_pendingHover{-1, -1};
    QPoint m_pendingHoverViewport;
    // ---- F35 手势状态(片5) ----
    void gestureBeginAt(const QPoint& viewportPos);
    void gestureMoveTo(const QPoint& viewportPos);
    void gestureFinish();
    bool m_gestureEnabled = false;
    Qt::MouseButton m_gestureTrigger = Qt::RightButton;
    int  m_gestureMinSeg = 40;
    std::function<QString(const QString&)> m_gestureLookup;
    std::function<QString(const QString&)> m_gestureTitles;
    bool m_gestureActive  = false;    // 触发键按住(拥有事件流)
    bool m_gestureStarted = false;    // 已达 8px 静态阈值(轨迹/HUD 起)
    Qt::MouseButton m_gestureInitiator = Qt::NoButton;
    QPoint m_gesturePressPos;
    bool m_eatNextContextMenu = false;
    int  m_gestureBottomInsetCache = 0;   // overlay 惰性建前的 inset 暂存
    GestureRecognizer m_gestureRec;
    GestureOverlay*   m_gestureOverlay = nullptr;

    enum class Mode { Fit, Actual, Free, FitWidth };
    // P13：切图前捕获的旧图视图状态（锁定缩放/平移用）。
    struct PriorView {
        bool    valid = false;
        Mode    mode  = Mode::Fit;
        qreal   scale = 1.0;
        QPointF centerRatio{0.5, 0.5};   // 视口中心在旧显示图内的相对位置（0..1）
    };
    PriorView capturePriorView() const;   // 须在替换 pixmap 前调用
    // 新图装载后决定视图：锁定且有前态时沿用旧模式/倍率并映射平移，否则默认策略。
    void applyViewPolicy(const PriorView& prior, const QSize& displaySize);
    // P13d：每图记忆条目 = 视图前态 + 显示朝向。
    struct ViewMemState {
        PriorView view;
        int  rotation = 0;
        bool flipH = false;
        bool flipV = false;
    };
    void applyTheme();                // 由 m_theme 重设画布底色与占位文字色（带兜底）
    void setAbsoluteScale(qreal s);   // 围绕视图中心，钳制到 [kMin,kMax]
    void zoomBy(qreal factor);        // 围绕视图中心相对缩放
    void refit();                     // fitInView + 同步 m_scale(FitWidth 时按宽)
    void refitWidth(bool toTop);
    QImage overlayThumb(const QImage& shown) const;   // 鸟瞰缩略:长图是竖条,其余 180 边长
    void updateOverlay();             // 显隐规则 + 同步可见矩形
    void positionOverlay();           // 摆到视口右下角
    void positionMagnifier();         // 片G1:画中画面板摆到视口右上角
    void updateMagnifierAt(const QPoint& viewportPos);   // 片G1:喂光标下显示像素给面板
    void refreshMagnifierFocus();     // 片G1:按末次悬停重算聚焦点(缩放/换图/恢复视图后)
    void refreshMagnifierSource();    // 片G1:刷新面板采样源(显示帧,换帧/朝向时)
    void refreshMagnifierReadout();   // F04 片2:按聚焦点重算源真值读数并发信号
    void updateSampleMarker();        // B3-03:画布取样框 / 图钉跟随取样点
    // F04 片2:显示像素 → 源真值取样(与 pickHitTest 共口径,免取色模式门控)。
    bool sourceProbeAtDisplay(const QPoint& disp, QColor& outColor,
                              QPoint& outSrc) const;
    void positionMagnifierHint();     // F04 片3:提示丸底部居中
    void syncMouseTracking();         // 片G1:取色或放大面板任一激活即开视口悬停追踪
    void stopMovie();                             // 停止并销毁 m_movie（idempotent）
    void stopFrameSequence();                     // 停止并销毁 m_player（idempotent）
    void setDisplayImage(const QImage& shown);   // 装载已是显示态的图（含 overlay 缩略数据）
    void applyOrientation();          // 由 m_displayBase 经旋转/翻转算出显示图并重载
    // 16d:源与 8-bit 显示基准同步更新。复核修正(中5):Alpha 语义在此按源
    // 帧实测定谳(展示缓冲格式不可反推——WIC/TIFF 把不透明源正规化为
    // ARGB32);动画换帧传 keepAlphaVerdict=true 沿用首帧判定,免逐帧扫描。
    void updateSourceAndDisplayBase(const QImage& img,
                                    bool keepAlphaVerdict = false,
                                    std::optional<bool> knownHasAlpha = std::nullopt);
    QImage orientedCopy(const QImage& base) const;         // 按当前朝向变换任意基准帧
    void applyDisplayColorUpdate();
    void attachViewportOverlayTracker();
    void syncViewportOverlays();
    bool pickHitTest(const QPointF& viewportPos, QColor& outColor, QPoint& outImgPos) const;
    void  finishCropMode();                            // 退出圈选态（恢复拖拽/光标）
    QRect bandToSourceRect(const QRect& band) const;   // 视口框 → 源图像素矩形（钳制）
    void  rebuildCompareBefore();                      // 片F5:before 源 → 降8 + 当前朝向显示缓存

    janus::plugin::IThemeService* m_theme  = nullptr;   // 不拥有；主题取色源
    bool                 m_applyingTheme   = false;
    QGraphicsScene*      m_scene           = nullptr;
    QGraphicsPixmapItem* m_item            = nullptr;
    QLabel*              m_placeholder     = nullptr;
    AerialOverlay*       m_overlay         = nullptr;
    MagnifierPanel*      m_magnifier       = nullptr;  // 片G1 画中画放大面板(懒创建)
    bool                 m_magnifierEnabled = false;
    int                  m_magnifierCorner  = 0;  // F04 片3:0右上 1右下 2左下 3左上
    QLabel*              m_magnifierHint   = nullptr;  // F04 片3:快捷键提示丸
    QTimer*              m_magnifierHintTimer = nullptr;  // 终轮低2:可重启单发,防旧定时器隐新丸
    // F04 确认轮低1:读数信号载荷去重(动画帧双路刷新只发一次)。
    bool   m_lastReadoutSent = false;
    bool   m_lastReadoutValid = false;
    int    m_lastReadoutZoom = 0;
    QPoint m_lastReadoutSrc;
    QColor m_lastReadoutColor;
    QPoint               m_lastHoverViewportPos{-1, -1};  // 片G1 末次悬停(缩放/平移刷新用)
    QMovie*              m_movie           = nullptr;  // non-null while playing animation
    FrameSequencePlayer* m_player          = nullptr;  // F18 片3b:APNG 播放体
    // F18 HUD 片1:统一控制适配器(parent=播放体,随 stop* 同步销毁)。
    AnimPlaybackController* m_animCtrl     = nullptr;
    quint64 m_animInstallGen = 0;   // 联审:装载重入世代(stop* 发信号期)
    base::PerfContext m_perfContext;
    bool m_perfPendingPaint = false;
    ImageCropController  m_crop;
    ImageCompareRenderer m_compare;
    QVector<QPointer<QWidget>> m_viewportOverlays;
    QPointer<QWidget>    m_trackedViewport;
    QObject*             m_viewportWatcher = nullptr;
    qsizetype            m_viewportChildCount = -1;
    bool                 m_pickerMode      = false;
    bool                 m_wheelNavigates  = false;
    // 片2 棋盘格:开关 + 当前显示帧是否含 Alpha(setDisplayImage 逐帧更新,
    // 动画帧同经该口)+ 瓦片缓存(舞台色/DPR 变即按键失配重建)。
    bool                 m_checkerboard    = false;
    bool                 m_itemHasAlpha    = false;
    QSet<int>            m_movieAlphaTested;   // 确认轮:QMovie 已实测帧号(循环回卷不重扫)
    QPixmap              m_checkerTile;
    QColor               m_checkerStageKey;
    int                  m_checkerTileSide = 0;   // 复核修正 低4:格径入缓存键(FontChange 失配重建)
    bool                 m_lockZoom        = false;   // P13 锁定缩放（切图保持模式/倍率）
    bool                 m_lockPan         = false;   // P13 保持平移（中心比例映射）
    bool                 m_upscaleSmallFit = false;   // P13c 小图放大适应窗口
    PriorView            m_transientPrior;            // 加载过渡暂存前态（消费一次）
    bool                 m_viewMemoryEnabled = false; // P13d 每图记忆开关
    QHash<QString, ViewMemState> m_viewMemory;        // P13d key(路径)→状态
    QStringList          m_viewMemoryLru;             // 访问序：头旧尾新
    bool                 m_overlayEnabled  = true;
    bool                 m_overlayThumbDirty = false;
    Mode                 m_mode            = Mode::Fit;
    qreal                m_scale           = 1.0;
    qreal                m_nativeRotateAccum = 0.0;
    bool handleNativeGesture(QEvent* e);
    janus::core::FloatPreviewOptions m_floatPreview;          // B3-T2: EXR 浮点通道与曝光预览参数
    janus::core::DisplayProfileInfo  m_displayProfile;        // B3-T1: 当前屏幕 ICC 配置文件
    janus::core::DisplayColorSettings m_displayColorSettings; // B3-T1: 显示色彩管理与 HDR 色调映射开关
    QImage               m_source;                 // 原始图像（朝向变换的输入；高位深保留,取色/编辑链真值取样）
    mutable QImage       m_displayBase;            // 16d:显示基准帧（高位深降 8 缓存,朝向变换只作用于它）
    int                  m_rotation        = 0;    // 0/90/180/270，顺时针
    bool                 m_flipH           = false;
    bool                 m_flipV           = false;

    void applyViewMemState(const ViewMemState& s);   // R1 终审:恢复共用体
    ViewMemState m_replaceState;                      // R1 终审:替换包夹快照
    bool         m_replaceValid = false;

    static constexpr qreal kMin  = 0.02;
    static constexpr qreal kMax  = 64.0;
    static constexpr qreal kStep = 1.25;
    static constexpr int   kOverlayMaxEdge = 180;
    static constexpr int   kOverlayMargin  = 16;   // B3-02 / B3-03:浮层离画布边 16
    static constexpr int   kViewMemoryCap  = 100;   // P13d 每图记忆容量上限
};

}  // namespace janus::ui
