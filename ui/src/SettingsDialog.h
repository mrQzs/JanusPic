#pragma once

#include <QDialog>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>
#include <utility>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QRadioButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTimer;
class QProgressBar;
class QPushButton;
class QToolButton;

namespace janus::base { class AutostartManager; }
namespace janus::core { class ICoreContext; }

class QVBoxLayout;

namespace janus::ui {

class AssocFormatTile;
class AssocOnboardingBanner;
class AssocSummaryRing;
class CacheUsageBar;
class DefaultAppsHandoffDialog;
class GestureMap;
class SegmentedControl;
class SettingsGroup;
class UpdateChecker;
class UpdateInstaller;
struct UpdateRelease;

// 偏好对话框:左导航 + 分页,即时生效。仅 MainWindow 使用(内部类,非导出)。
class SettingsDialog : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(janus::core::ICoreContext* ctx, QWidget* parent = nullptr);
    // 显式析构下沉 cpp:m_autostart 是前置声明类型的 unique_ptr,隐式析构
    // 会在只见头文件的 TU 里展开成不完整类型删除。
    ~SettingsDialog() override;

    // 看图窗视图态初值由 MainWindow 在 exec() 前注入(对话框不直接持有这些键)。
    void setViewerState(int thumbnailSize, bool hudDefault, bool thumbStripVisible);
    // 片9:缩略图内存查询注入(用量条第二段;MainWindow 提供,测试可注入
    // 常量)。注入即刷新一次。
    void setThumbnailUsageProvider(std::function<qint64()> provider);
    // The owning viewer approves and freezes its unsaved document before
    // launching an installer, then handles cancellation/failure or real exit.
    void setUpdateInstallCallbacks(std::function<bool()> beforeInstall,
                                   std::function<void(bool)> finished) {
        m_beforeUpdateInstall = std::move(beforeInstall);
        m_updateInstallFinished = std::move(finished);
    }
    void done(int result) override;

    // B10-10「恢复默认」:pageObjectName 空 = 全部页,否则只恢复那一页(如 "generalPage")。
    // 底栏按钮先弹范围确认;测试与内部直接调用。
    void restoreDefaults(const QString& pageObjectName = {});
    // B10-10:搜不到设置项时「在全部功能中搜索」——MainWindow 打开前开启,关窗后读查询。
    void setPaletteSearchAvailable(bool available);
    // B10-10 无结果:查询词其实是个功能(不是偏好设置)时,说清它在哪、现在能不能用。
    // MainWindow 注入;返回空 = 不解释。
    void setCommandHint(std::function<QString(const QString& query)> hint);
    // B10-08:快捷键页「常用快捷键」(标题, 按键原文);MainWindow 按当前真实绑定注入,只读。
    void setCommonShortcuts(const QList<QPair<QString, QString>>& items);
    QString paletteQuery() const { return m_paletteQuery; }

    int  pageCountForTest() const;            // 导航/分页项数(测试可见)
    bool hasKeysPageForTest() const;          // 快捷键区是否出现
    // F34 片4:按导航标题定页(帮助菜单直达「文件关联」);未知标题不动作。
    void showPage(const QString& title);

    // 「默认应用」页 URI:按官方支持矩阵(22000.1817/22621.1555/22631+)
    // 判定 registeredAppUser 深链,ubr 为 HKLM CurrentVersion\UBR;未达标
    // 回退总页。
    static QString defaultAppsUri(int winBuild, int ubr);
    // 测试注入:文件关联两按钮写入的注册表根(缺省真实 HKCU\Software)。
    void setAssocRegistryRootForTest(const QString& root);
    // F34 片3:有效默认探测注入(生产 = DefaultAppProbe COM;测试注入假
    // 谓词)。注入即重算引导横幅可见性与计数。
    void setDefaultProbeForTest(std::function<bool(const QString&)> probe);
    // 「稍后」是进程级会话态(跨设置窗实例),测试用例间须显式复位。
    static void resetAssocOnboardSessionForTest();

    // F14 片4:自启后端注入(生产缺省 = 真 HKCU Run 键;测试注入 ini 工厂
    // 版)。注入即重刷三态行呈现。
    void setAutostartManagerForTest(
        std::unique_ptr<janus::base::AutostartManager> mgr);

signals:
    void thumbnailSizeChanged(int px);
    void hudDefaultChanged(bool on);
    void thumbStripVisibleChanged(bool visible);
    // P25 扩容:即时生效项经信号交给 MainWindow 应用。
    void fontScalePercentChanged(int percent);
    void statusBarVisibleChanged(bool visible);
    void wheelNavigatesChanged(bool navigates);
    void wrapAroundChanged(bool wrap);
    void prefetchNeighborsChanged(int n);
    // P13 视图锁定:切图保持缩放/平移(即时生效,MainWindow 应用到 ImageView)。
    void lockZoomChanged(bool on);
    void lockPanChanged(bool on);
    void upscaleSmallChanged(bool on);   // P13c:小图放大适应窗口
    void perImageViewChanged(bool on);   // P13d:记住每张图视图状态
    // S-SETTINGS 片2 补缺行:即时生效项经信号交 MainWindow 应用。
    void thumbStripAreaChanged(Qt::DockWidgetArea area);   // 缩略图栏位置(底/顶)
    void checkerboardChanged(bool on);                     // 透明背景棋盘格
    // B3-T1: 显示色彩管理与 HDR 色调映射设置变更(即时生效,MainWindow 重读应用)。
    void displayColorChanged();
    // F34 片3:交接成功后请求主窗状态栏 toast(对话框自身无状态栏)。
    void statusToastRequested(const QString& message);
    // F14 片4:托盘配置(ui/tray/*)任一开关变化——装配层重读并应用
    // (qOLWC/图标显隐/热键注销重注,applyTrayConfig,片6)。
    void trayConfigChanged();
    // F35 片4:手势配置(ui/gestures/*)/映射任一变化——装配层重读应用
    // (applyGestureConfig + GestureMap reload,片5)。
    void gestureConfigChanged();
    // B10-02 使用模式:换当前模式 / 各模式工具栏回出厂布局(MainWindow 应用)。
    void usageModeChangeRequested(const QString& configId);
    void modeLayoutsResetRequested();
    // B10-07 GPU 渲染附注「立即重启」:由 MainWindow 合上设置窗后走退出 + 重启。
    void restartRequested();

protected:
    void changeEvent(QEvent* e) override;   // 主题切换重打导航图标(位图非 QSS)
    // 边距裸输入框失焦空值回填最近有效值(editingFinished 仅 Acceptable 才发)。
    bool eventFilter(QObject* obj, QEvent* e) override;

private:
    // 注册一页到 nav+stack;iconId 取 IconRepository(icons.js 同源)。
    void addPage(const QString& title, const QString& iconId, QWidget* page);
    void retintNavIcons();   // 按当前主题重着色导航图标(选中行强调色)
    void applySearchFilter();   // 跨分类搜索,过滤组/行/分隔线并定位命中页
    void flashSaved(QWidget* source = nullptr);   // 片6:「已自动保存」闪现(设计 .saved);
                                                  // 给了来源控件就点亮它那一行的「刚刚改动」
    void clearChangedRow();
    void applyThemeByMode();    // 主题跟随使用模式:写键并按当前模式换主题
    void wireAutoSaveFlash();   // 片6:控件级通配接线(建页后一次挂全)
    void refreshCacheUsage();   // 片9:用量条取数(会话帧缓存+注入缩略图)
    QWidget* buildAppearancePage();
    QWidget* buildPerformancePage();
    SettingsGroup* buildEditRecordGroup(QWidget* page);   // B7-T4 编辑记录
    QWidget* buildGeneralPage();
    QWidget* buildTrayPage();        // F14 片4:托盘与后台(5 开关 + 说明卡)
    void     refreshAutostartRow();  // 自启三态呈现(注册表现读,T6)
    void     refreshTrayStatus();    // 托盘状态胶囊:运行中 / 驻留时显示 / 不可用
    void     syncScreenshotHotkeyControls();
    void     applyScreenshotGlobalHotkeyEnabled(bool enabled);
    void     applyScreenshotHotkeyText(const QString& text, QWidget* flashSource = nullptr);
    void     setScreenshotHotkeyHint(const QString& text, const QString& tone);
    void     setScreenshotHotkeyCaptureSuspended(bool suspended);
    QWidget* buildGesturesPage();    // F35 片4:鼠标手势(开关/触发/灵敏度/映射)
    void     rebuildGestureMappingRows();   // 映射列表重渲(删除/录制/重置后)
    QWidget* buildFileAssocPage();   // P25 文件关联(HKCU 注册 + 系统设置引导)
    QWidget* buildPrintPage();       // F06 片2 打印默认值(print/default/*)
    QWidget* buildKeysPage();        // 命令未注册返回 nullptr
    void     refreshAssocCount();
    // F34 片3:横幅可见性与计数(有效默认探测态 + 稍后/不再提示闸)。
    void     refreshAssocBanner();
    void     openAssocHandoff(const QStringList& formats);     // 弹交接对话框
    void     confirmAssocHandoff(const QStringList& formats);  // 注册+深链+toast
    void     confirmRestoreDefaults();   // B10-10:范围确认(这一页 / 全部页)后再恢复
    // B10-02 检查更新的行内状态:状态字 / 进度条 / 发现新版本卡 / 失败后的复制与重试。
    enum class UpdateState { Idle, Checking, Latest, Found, Downloading, Verified, Failed };
    UpdateState m_updateState = UpdateState::Idle;
    void     setUpdateState(UpdateState state, const QString& text = {});
    void     refreshUpdateDesc();
    void     startUpdateCheck();
    void     startUpdateDownload();
    void     positionSearchHint();       // 搜索框右端「Ctrl+K / N 项」
    void     refreshPageTitle();
    void     commitFontScale();   // 字号缩放提交:先写 config 再发信号,值未变不动作

    janus::core::ICoreContext* m_ctx = nullptr;
    QListWidget*    m_nav   = nullptr;
    QStackedWidget* m_stack = nullptr;
    QStringList m_navIconIds;   // 与导航行同序,主题变化时重渲
    QLabel*     m_headIcon = nullptr;   // 片4 头部图标牌(accent-soft 底)
    QLineEdit*  m_search   = nullptr;   // 片4 设置搜索框(Ctrl+K 聚焦)
    QLabel*     m_noSearchResults = nullptr;
    // B10 外壳:搜索框读数、页标题、「也在其他页」跳转卡、无结果态、命中行。
    QLabel*     m_searchHint = nullptr;
    QLabel*     m_pageTitle  = nullptr;
    QFrame*     m_jumpBox    = nullptr;
    QLabel*     m_jumpTitle  = nullptr;
    QVector<QPushButton*> m_jumpRows;
    QVector<int> m_jumpPages;
    QWidget*    m_emptyState = nullptr;
    QPushButton* m_paletteSearchBtn = nullptr;
    QPointer<QWidget> m_hitRow;
    QString     m_paletteQuery;
    // 片6 「已自动保存」闪现(即时生效模型的落盘反馈,变更后 1.6s 自隐)。
    QWidget* m_savedTag   = nullptr;
    QLabel*  m_savedIcon  = nullptr;    // ✓ 图标(Success 色,主题重打)
    QTimer*  m_savedTimer = nullptr;
    bool m_hasKeysPage = false;

    // 外观与主题页(供 Task 5 restoreDefaults / setViewerState 注入复用)
    QRadioButton* m_themeLight = nullptr;
    QRadioButton* m_themeDark  = nullptr;
    QSlider*      m_thumbSize  = nullptr;
    QLabel*       m_thumbSizeLabel = nullptr;
    QCheckBox*    m_hudDefault = nullptr;
    QCheckBox*    m_thumbStrip = nullptr;
    QCheckBox*    m_displayIcc = nullptr;       // B3-T1 显示器 ICC 色彩管理
    QCheckBox*    m_hdrToneMap = nullptr;       // B3-T1 HDR 受控色调映射到 SDR
    QComboBox*    m_hdrToneMapMode = nullptr;   // B3-T1 色调映射曲线 (ACES / Reinhard)
    QLabel*       m_displayIccStatus = nullptr; // B3-T1 当前屏幕 ICC 状态只读标签

    // 性能与缓存页(供 Task 5 restoreDefaults 复用)。片7:预设改分段
    // (0=省内存 1=平衡 2=流畅 3=自定义,设计 .sseg)。
    SegmentedControl* m_memPresetSeg = nullptr;
    QSpinBox*     m_memBudget   = nullptr;
    QSpinBox*     m_memMaxMp    = nullptr;

    // 常规/文件操作页(供 Task 5 restoreDefaults 复用)。片3b:二元选项
    // radio 对换分段控件(设计 .sseg,索引语义见各建点注释)。
    SegmentedControl* m_safeSeg   = nullptr;     // 0=擦除全部 1=保留拍摄参数
    SegmentedControl* m_deleteSeg = nullptr;     // 0=移到回收站 1=永久删除
    QCheckBox*    m_confirmOverwrite = nullptr;  // A5:覆盖前确认
    QCheckBox*    m_confirmTrash = nullptr;      // B2-11:移到回收站前确认
    UpdateChecker* m_updateChecker  = nullptr;   // A4:检查更新
    UpdateInstaller* m_updateInstaller = nullptr;
    std::function<bool()> m_beforeUpdateInstall;
    std::function<void(bool)> m_updateInstallFinished;
    bool m_updateInstallPending = false;
    QLabel*        m_updateNote     = nullptr;   // A4:检查状态字(检查中 / 最新 / 发现 / 失败…)
    QLabel*        m_updateDesc     = nullptr;   // 当前版本 · 上次检查
    QPushButton*   m_checkUpdateBtn = nullptr;
    QProgressBar*  m_updateProgress = nullptr;
    QPushButton*   m_updateCancel   = nullptr;
    QPushButton*   m_updateCopy     = nullptr;
    QPushButton*   m_updateRetry    = nullptr;
    QWidget*       m_updateCard     = nullptr;   // 发现新版本卡(外壳:显隐 + 上方留白)
    QLabel*        m_updateCardTitle = nullptr;
    QLabel*        m_updateCardBody = nullptr;
    QPushButton*   m_updateInstall  = nullptr;
    QPushButton*   m_updateNotes    = nullptr;
    std::unique_ptr<UpdateRelease> m_pendingRelease;
    QString        m_updateError;
    bool           m_updateRetryDownload = false;
    bool           m_updateCancelled = false;
    QComboBox*     m_usageMode      = nullptr;   // B10-02 当前模式
    QWidget*       m_gpuRestartRow  = nullptr;   // B10-07:改了 GPU 渲染后的附注(立即重启 / 稍后)
    bool           m_gpuInitial     = false;
    bool           m_gpuColorInitial = false;
    SettingsGroup* m_commonKeysGroup = nullptr;  // B10-08 常用快捷键(只读)
    QToolButton*   m_trayAutostartRetry  = nullptr;   // B10-03:写入失败后重试
    QLabel*        m_trayStatus = nullptr;            // B10-03 状态组:托盘图标此刻的状态胶囊
    QToolButton*   m_trayAutostartSystem = nullptr;   // B10-03:去系统设置管理启动项
    bool           m_trayAutostartWanted = false;
    SegmentedControl* m_printOrientation = nullptr;   // B10-09 纵向 / 横向
    QWidget*       m_printPreview = nullptr;          // B10-09 页边距示意
    QPushButton*   m_usagePrompt    = nullptr;
    QPointer<QWidget> m_changedRow;               // 亮着「刚刚改动」的设置行
    QLabel*        m_noResultsHint  = nullptr;   // B10-10 无结果时的说明(查询词是功能而非设置)
    std::function<QString(const QString&)> m_commandHint;
    QCheckBox*     m_checkOnLaunch  = nullptr;   // 片3:启动时自动检查
    QCheckBox*     m_silentAutoStage = nullptr;  // 类 Chrome 后台无感静默预下载与退出升级
    QComboBox*     m_language       = nullptr;   // A2:system / zh_CN / en_US

    // P25 扩容成员
    QRadioButton* m_themeAuto = nullptr;
    QRadioButton* m_themeByMode = nullptr;   // 跟随使用模式(默认):看图绿白,修图红黑
    QSlider*      m_fontScale = nullptr;
    QTimer*       m_fontScaleCommitTimer = nullptr;   // 键盘/滚轮调值防抖提交
    int           m_fontScaleCommitted = 100;         // 上次已提交(写键+发信号)的值
    QCheckBox*    m_statusBarVisible = nullptr;
    QSlider*      m_decodeThreads = nullptr;       // A6:解码线程数(重启生效;片7 滑杆)
    QCheckBox*    m_gpuCanvas = nullptr;           // 片8:GPU 画布(重启生效)
    QCheckBox*    m_gpuColorPipeline = nullptr;    // v1.1.0:GPU 16-bit 色彩与 3D-LUT 管线(重启生效)
    SegmentedControl* m_rawSeg   = nullptr;        // 0=嵌入预览 1=完整解码
    SegmentedControl* m_wheelSeg = nullptr;        // 0=切换图片 1=缩放
    // S-SETTINGS 片2:启动三选(设计 常规·启动时)替代原「恢复上次会话」开关。
    QComboBox*    m_startupMode = nullptr;         // restore / blank / folder
    QLineEdit*    m_startupFolder = nullptr;       // folder 模式的目录(只读展示)
    QPushButton*  m_startupFolderBrowse = nullptr;
    SegmentedControl* m_thumbAreaSeg = nullptr;    // 片2:缩略图栏位置 0=底 1=顶
    QCheckBox*    m_checkerboard = nullptr;        // 片2:透明背景棋盘格
    QCheckBox*    m_singleInstance = nullptr;   // A3:单实例运行(重启生效)
    QCheckBox*    m_wrapAround = nullptr;
    QCheckBox*    m_lockZoom = nullptr;   // P13:切图保持缩放倍率(默认勾选)
    QCheckBox*    m_lockPan  = nullptr;   // P13:切图保持平移位置(默认勾选)
    QCheckBox*    m_upscaleSmall = nullptr;   // P13c:小图放大适应窗口(默认关)
    QCheckBox*    m_perImageView = nullptr;   // P13d:记住每张图视图状态(默认开)
    QSlider*      m_slideInterval = nullptr;   // 片7:设计 .sslider(1–30 秒)
    QSlider*      m_prefetch = nullptr;        // 片7:设计 .sslider(0–8 张)
    QVector<AssocFormatTile*> m_assocTiles;   // 片1:格式族富卡(一卡多扩展)
    QLabel*       m_assocCount = nullptr;
    // F34 片2:汇总环 + 组计数标签(与 formatCatalog 同序);二者呈现
    // 「注册态」(config 持久集),与磁贴勾选草稿分离。
    AssocSummaryRing* m_assocRing = nullptr;
    QVector<QLabel*>  m_assocGroupCount;
    // F34 片3:引导横幅 + 复用型交接对话框 + 注册结果文案(原页内局部)。
    AssocOnboardingBanner*    m_assocBanner  = nullptr;
    DefaultAppsHandoffDialog* m_assocHandoff = nullptr;
    QLabel* m_assocNote = nullptr;
    // 有效默认探测谓词(生产 = DefaultAppProbe;测试注入)。
    std::function<bool(const QString&)> m_assocProbe;
    // 文件关联按钮写入根(测试注入隔离根,见 setAssocRegistryRootForTest)
    QString m_assocRoot = QStringLiteral("HKEY_CURRENT_USER\\Software");

    // F14 片4:托盘与后台页。自启行状态以注册表为唯一真源(不落 config),
    // 其余四开关落 ui/tray/* 并发 trayConfigChanged。
    QCheckBox* m_trayCloseToTray   = nullptr;
    QCheckBox* m_trayAutostart     = nullptr;
    QCheckBox* m_trayAlwaysShow    = nullptr;
    QCheckBox* m_trayClipboardCard = nullptr;
    QCheckBox* m_trayHotkey        = nullptr;
    QLabel*      m_trayAutostartNote  = nullptr;   // 残留/失败提示
    QToolButton* m_trayAutostartClear = nullptr;   // StaleOrForeign「清除」
    std::unique_ptr<janus::base::AutostartManager> m_autostart;
    QCheckBox*        m_shotGlobalHotkey  = nullptr;
    QComboBox*        m_shotHotkeyPreset  = nullptr;
    QPushButton*      m_shotHotkeyRecordBtn = nullptr;
    QLabel*           m_shotHotkeyHint    = nullptr;
    QCheckBox*        m_keysShotGlobalHotkey = nullptr;
    QComboBox*        m_keysShotHotkeyPreset = nullptr;
    QPushButton*      m_keysShotHotkeyRecordBtn = nullptr;
    QLabel*           m_keysShotHotkeyHint = nullptr;
    quint64           m_hotkeyStatusSub   = 0;
    quint64           m_keybindingsSub    = 0;
    bool              m_shotCaptureSuspended = false;
    QCheckBox*        m_shotWindowShadow  = nullptr;
    QCheckBox*        m_shotAutoOcrIndex  = nullptr;
    SegmentedControl* m_shotArchiveFormat = nullptr;
    QComboBox*        m_shotRetentionDays = nullptr;
    QComboBox*        m_shotMaxSpaceGb    = nullptr;

    // F35 片4:鼠标手势页。开关/触发键/灵敏度落 ui/gestures/*;映射经
    // GestureMap(即写即 sync),变更发 gestureConfigChanged。
    QCheckBox*        m_gestureEnabled = nullptr;
    SegmentedControl* m_gestureTrigger = nullptr;   // 0=右键 1=中键
    SegmentedControl* m_gestureSens    = nullptr;   // 0=低 1=中 2=高
    QWidget*          m_gestureRowsHost = nullptr;  // 映射行容器
    QGridLayout*      m_gestureRowsLay  = nullptr;
    std::unique_ptr<GestureMap> m_gestureMap;

    // 打印默认值页(F06 片2:print/default/*，工作台首次/恢复默认的基线)
    QComboBox* m_printPaper       = nullptr;
    // 设计 .mrg 裸数字输入框(无步进按钮),0–60 校验器 + textChanged 落库。
    QLineEdit* m_printMarginTop    = nullptr;
    QLineEdit* m_printMarginBottom = nullptr;
    QLineEdit* m_printMarginLeft   = nullptr;
    QLineEdit* m_printMarginRight  = nullptr;
    QSpinBox*  m_printCopies       = nullptr;
    // 片5:四向联动锁(默认开,改一向同步四向;不持久化,会话态)。
    QToolButton* m_printLock = nullptr;
    bool m_marginSyncGuard = false;      // 联动回写防重入
    QLabel* m_assocNoteIcon = nullptr;   // 关联页警示条图标(主题重打)
    // 片9:缓存用量条(帧缓存经会话查询;缩略图内存由 MainWindow 注入)。
    CacheUsageBar* m_usageBar = nullptr;
    std::function<qint64()> m_thumbUsage;
};

}  // namespace janus::ui
