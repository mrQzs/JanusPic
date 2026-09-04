#pragma once

#include <QCache>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QList>
#include <QSet>
#include <QStringList>
#include <QThreadPool>
#include <QWidget>

#include <atomic>
#include <functional>
#include <memory>

class QFrame;
class QLabel;
class QPushButton;
class QSlider;
class QTimer;
class QVariantAnimation;

namespace janus::core   { class IImageSourceRegistry; }
namespace janus::plugin { class IFavoritesService; }

namespace janus::ui {

class SegmentedControl;
class SlideshowController;

// P15 放映设置（打开时读入、关闭时回传持久化）。
struct SlideshowSettings {
    int  intervalSec = 5;
    int  transition  = 1;     // 0 无 / 1 淡入 / 2 滑动 / 3 缩放
    bool kenBurns    = true;  // 设计默认开（沉浸运镜）
    bool loop        = true;
    bool shuffle     = false;
    bool showInfo    = true;
};

// 全屏恒暗幻灯片呈现窗口。内部非导出类，仅 MainWindow 使用。
// P15 增强：双层交叉转场（淡入/滑动/缩放/无）+ Ken Burns 运镜 +
// 分段刻度进度（每张一段，当前段实时填充，点击跳转）+ 时间读数 +
// 循环/随机/信息开关 + 放映设置浮层 + 信息浮层（EXIF·相机）+ 暗角。
class SlideshowWindow : public QWidget {
    Q_OBJECT
public:
    SlideshowWindow(janus::core::IImageSourceRegistry* sources,
                    const QStringList& paths, int startIndex,
                    const SlideshowSettings& settings,
                    QWidget* parent = nullptr);
    ~SlideshowWindow() override;

    SlideshowController* controllerForTest() const { return m_ctrl; }
    // 片2 测试探针:当前会话设置快照(转场/运镜等经 UI-Kit 控件驱动后回读)。
    SlideshowSettings currentSettingsForTest() const { return currentSettings(); }
    QString displayedPathForTest() const { return m_displayedPath; }

    // D9 放映中收藏:MainWindow 起窗后注入供应器,每次使用现查
    // ServiceLocator——favorites 插件运行时卸载后自然降级为隐藏,
    // 不持裸指针(悬空风险)。供应器返回 nullptr → 顶栏 ★ 按钮隐藏。
    using FavoritesProvider = std::function<janus::plugin::IFavoritesService*()>;
    void setFavoritesProvider(FavoritesProvider provider);
    // 收藏态外部变化(favorites.changed / 插件装卸)时由 MainWindow 转调,
    // 立即重查供应器刷新 ★ 显隐与状态。
    void refreshFavoritesState() { refreshFavoriteButton(); }

signals:
    void closing(const janus::ui::SlideshowSettings& settings);   // 关闭回传持久化

protected:
    void paintEvent(QPaintEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void closeEvent(QCloseEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    // 复核修正 M1:字号变化重施 HUD 度量/图标;DPR 变化走 event()
    // (Qt6 DevicePixelRatioChange 不进 changeEvent)。
    void changeEvent(QEvent*) override;
    bool event(QEvent*) override;

private:
    class TickBar;
    struct SlideDecodeResult {
        quint64 generation = 0;
        QString path;
        QImage image;
        QString exifText;
        bool stale = false;
    };

    void buildChrome();
    void buildSettingsPopover();
    void onIndexChanged(int index, const QString& path);
    void requestDecode(const QString& path, quint64 generation);
    void applyDecodedSlide(const SlideDecodeResult& result);
    void cacheDecodedSlide(const SlideDecodeResult& result);
    void onPlayingChanged(bool on);
    void showChrome();
    void hideChrome();
    void updateInfoOverlay(const QString& text);
    void updateTimeLabel();
    void applyShuffle(bool on);
    SlideshowSettings currentSettings() const;
    QRectF kenBurnsSource(const QImage& img, double progress, int seed) const;

    janus::core::IImageSourceRegistry* m_sources = nullptr;
    SlideshowController* m_ctrl = nullptr;
    QStringList m_paths;

    // 双层交叉转场：previous 淡出 / current 淡入。
    QImage m_current;
    QImage m_previous;
    QString m_requestedPath;
    QString m_displayedPath;
    QVariantAnimation* m_transition = nullptr;   // 0..1
    int    m_transitionKind = 1;
    bool   m_kenBurns = true;
    bool   m_showInfo = true;

    // 顶部信息浮层
    QWidget* m_topBar = nullptr;
    QLabel*  m_nameLabel = nullptr;
    QLabel*  m_exifLabel = nullptr;
    QLabel*  m_counterLabel = nullptr;
    QPushButton* m_favBtn = nullptr;              // D9 ★ 收藏
    FavoritesProvider m_favoritesProvider;        // 注入,用时现查(可空)
    void refreshFavoriteButton();                 // 随换片/切换刷新 ★ 态
    // S-SLIDE 片1:HUD 图标烙色(普通浅灰 / 勾选青锚点;深底位图须重渲)。
    void setHudIcon(QPushButton* b, const QString& id, bool accent);
    void applyHudStyleSheet();   // 深底 HUD 样式表(尺寸按当前字高派生)
    void refreshHudMetrics();    // 字号/DPR 变化重施尺寸与图标(含勾选态)

    // 底部控制条
    QWidget* m_controls = nullptr;
    TickBar* m_ticks = nullptr;
    QLabel*  m_timeLabel = nullptr;
    QPushButton* m_playBtn = nullptr;
    QPushButton* m_loopBtn = nullptr;
    QPushButton* m_shuffleBtn = nullptr;
    QPushButton* m_infoBtn = nullptr;

    // 放映设置浮层
    QFrame*  m_setPop = nullptr;
    QSlider* m_intervalSlider = nullptr;   // 片2:实体为 JanusSlider
    SegmentedControl* m_orderSeg = nullptr;   // 片2:顺序/随机段选
    QLabel*  m_intervalValue = nullptr;

    QTimer*  m_idleTimer = nullptr;
    QTimer*  m_frameTimer = nullptr;   // 进度/运镜重绘节拍

    QThreadPool m_decodePool;
    QList<QFutureWatcher<SlideDecodeResult>*> m_decodeWatchers;
    QSet<QString> m_decodeInFlight;
    QCache<QString, QImage> m_decoded;
    QHash<QString, QString> m_exifCache;
    QStringList m_cacheOrder;
    std::shared_ptr<std::atomic<quint64>> m_decodeGeneration;
    bool m_closeWhenIdle = false;
    bool m_closingEmitted = false;
};

}  // namespace janus::ui

Q_DECLARE_METATYPE(janus::ui::SlideshowSettings)
