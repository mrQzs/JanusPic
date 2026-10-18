#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>
#include <atomic>
#include <memory>

class QFrame;
class QHBoxLayout;
class QLabel;
class QPushButton;
class QResizeEvent;
class QStackedWidget;

namespace janus::core { class ICoreContext; }

namespace janus::ui {

class LogoBadge;     // 定义在 StateView.cpp（自绘 Janus 双色徽标，无 Q_OBJECT）
class LoadPreview;   // 片1:加载卡渐变预览块(StateView.cpp 内部)
class LoadSpinner;   // 片1:52px conic 环形加载环(StateView.cpp 内部)
class StateBadge;    // 片2:92px 圆形 state-ic 徽标(StateView.cpp 内部)
class ThumbnailLoader;   // 片3:最近 chips 缩略块异步解码

// 看图态「无图像」状态视图：欢迎/加载/错误/空文件夹四页（设计稿 P24）。内部非导出类，仅 MainWindow 使用。
class StateView : public QWidget {
    Q_OBJECT
public:
    enum class Kind { None, Welcome, Loading, Error, EmptyFolder };
    // 确认轮:MainWindow 级测试经 meta 属性读终态(类未导出,property 免头)。
    Q_PROPERTY(int kindForTest READ kindAsInt)

    explicit StateView(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    ~StateView() override;

    void setRecentFiles(const QStringList& paths);   // 仅影响 Welcome chips
    void setDailyModePromptVisible(bool visible);
    void showWelcome();
    // 片1:fullPath 供统计行取真实文件大小(缺省保持旧签名语义,只显文件名)。
    void showLoading(const QString& fileName, const QString& fullPath = QString());
    void showError(const QString& fileName, const QString& message);
    void showEmptyFolder(const QString& dirPath);    // 空文件夹整页态
    void clear();                                    // Kind::None + hide
    // 片4:拖拽悬停高亮(MainWindow dragEnter/Leave/drop 驱动;drop 处理
    // 链仍由 MainWindow 兜底,本视图只做视觉反馈)。
    void setDropHover(bool on);

    // ---- 测试钩子 ----
    Kind    currentKindForTest() const { return m_kind; }
    int     kindAsInt() const { return int(m_kind); }   // property 读口
    QString loadingTextForTest() const;
    qreal   loadingSpinnerAngleForTest() const;   // 片1:spinner 驱动状态回读
    QString errorTextForTest() const;
    int     recentChipCountForTest() const;
    int     recentProbedOkCountForTest() const { return m_probedOk.size(); }
    bool    dailyModePromptVisibleForTest() const;
    QColor  backgroundForTest() const { return m_bg; }

signals:
    void openRequested();
    void openFolderRequested();
    void retryRequested();
    void recentActivated(const QString& path);
    void cancelRequested();     // 加载态取消
    void openWithRequested();   // 错误态:用其他程序打开
    void skipRequested();       // 错误态:跳到下一张
    void dailyModeSelected();
    void usageModeSkipped();

protected:
    bool event(QEvent* e) override;             // DevicePixelRatioChange 重出栅格
    void changeEvent(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;   // 不透明主题底，遮住 ImageView 深色画布
    void resizeEvent(QResizeEvent* e) override; // dropzone 宽随视口钳制

private:
    QWidget* buildWelcomePage();
    QWidget* buildLoadingPage();
    QWidget* buildErrorPage();
    QWidget* buildEmptyFolderPage();
    void     applyTheme();
    void     rebuildRecentChips();
    void     updateRecentThumbnailDemand();
    void     cancelRecentThumbnailDemand();
    bool     recentThumbnailsVisible() const;
    void     relayoutErrorBox();   // 错误盒显式量宽定高(字体变化后重算)

    janus::core::ICoreContext* m_ctx = nullptr;
    Kind            m_kind  = Kind::None;
    QStackedWidget* m_stack = nullptr;
    bool            m_applyingTheme = false;

    LogoBadge*   m_logo      = nullptr;   // welcome
    QWidget*     m_welcome   = nullptr;
    QWidget*     m_dailyModePrompt = nullptr;
    QPushButton* m_dailyModeStart = nullptr;
    QPushButton* m_dailyModeSkip = nullptr;
    QHBoxLayout* m_recentRow = nullptr;
    QStringList  m_recentPaths;
    ThumbnailLoader* m_recentThumbs = nullptr;   // 片3:chips 缩略解码
    QLabel*      m_recentClock = nullptr;        // 片3:标题行 clock 图标
    QColor       m_chipOutline{0xdc, 0xde, 0xe0};   // 片3:缩略块描边(主题随动)
    QFrame*      m_dropzone = nullptr;           // 片4:dragOver 属性宿主
    QLabel*      m_dropIcon = nullptr;           // 片4:44px inbox 图标
    QColor       m_accent{0x00, 0x95, 0xb7};     // 片4:dragOver 图标染色
    QColor       m_faint{0x89, 0x8d, 0x91};

    QWidget*     m_loading     = nullptr;
    QLabel*      m_loadName    = nullptr;   // loading 文件名
    QLabel*      m_loadStat    = nullptr;   // 片1:统计行(正在解码 · 大小)
    quint64      m_statGen     = 0;         // 复核中1:异步大小回投世代守卫
    // 终审确认环定案:预检守卫=单调 epoch,**每次重建全量重探,无复用
    // 缓存**——「曾经存在」不是以后重新解码的许可(拔盘后主题重建曾借
    // 缓存把死路径送回解码器);任何重建(含空列表)推进 epoch,旧回投
    // 一律丢弃,ABA 不可能。m_probedOk 仅作本 epoch 去重+测试观测。
    quint64      m_probeEpoch = 0;
    QStringList  m_probedOk;
    bool         m_recentProbeActive = false;
    std::shared_ptr<std::atomic_bool> m_recentProbeCancel;
    LoadPreview* m_loadPreview = nullptr;   // 片1:渐变预览块
    LoadSpinner* m_spinner     = nullptr;   // 片1:conic 环

    QWidget*    m_error    = nullptr;
    QLabel*     m_errBox   = nullptr;     // error 信息盒
    StateBadge* m_errBadge = nullptr;     // 片2:image-off 徽标

    QWidget*    m_emptyFolder = nullptr;
    QLabel*     m_emptyPath   = nullptr;  // 空文件夹路径行
    StateBadge* m_emptyBadge  = nullptr;  // 片2:folder+search 徽标

    QColor   m_bg{Qt::white};             // 不透明主题底色
};

}  // namespace janus::ui
