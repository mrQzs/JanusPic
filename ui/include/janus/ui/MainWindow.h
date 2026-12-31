#pragma once

#include "janus/ui/janus_ui_export.h"
#include "janus/core/DisplayColor.h"
#include "janus/core/EditorSession.h"
#include "janus/ui/UsageModes.h"
#include <QList>
#include <QMainWindow>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <functional>
#include <memory>

class QAction;
class QCloseEvent;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDropEvent;
class QEvent;
class QImage;
class QMoveEvent;
class QResizeEvent;
class QShowEvent;
class QWidget;

namespace janus::core   { class ICoreContext; }
namespace janus::plugin { class IPluginManager; }

namespace janus::ui {

class ThumbnailStripUiService;
class ImageEditUiService;
class MainWindowPixelStorageTest;

class JANUS_UI_API MainWindow final : public QMainWindow {
    Q_OBJECT
    friend class ThumbnailStripUiService;
    friend class ImageEditUiService;   // P11：编辑服务读/换当前显示图
    friend class MainWindowPixelStorageTest;
public:
    explicit MainWindow(janus::core::ICoreContext* ctx,
                        janus::plugin::IPluginManager* pluginManager = nullptr,
                        QWidget* parent = nullptr);
    ~MainWindow() override;

    void openImage(const QString& path);   // 供浏览窗请求在看图窗打开
    // F45: open a file/folder/archive in a new tab (activates existing tab if already open,
    // or reuses the current tab when it is blank).
    Q_INVOKABLE void openImageInNewTab(const QString& path);
    // F21 浏览器片4:以 archive 上下文打开压缩包并定位到逻辑条目(id+
    // displayPath 双凭,设计 §3.2/§4.4;失败回退首图)。Q_INVOKABLE 供 E2E。
    Q_INVOKABLE void openPathInArchive(const QString& archivePath, int naturalId,
                                       const QString& displayPath);

    // R1/T2.4:全尺寸保证通道——像素外流/进编辑的 8 入口统一收口
    // (SafeSave/QuickSave/打印/复制/壁纸/编辑服务/undo 基态/编辑对话框)。
    // fullAvailable=false(超限/损坏)时敏感入口**中止并提示,零静默降级**。
    struct EnsureFullResult {
        QImage image;
        bool fullAvailable = false;
        janus::core::EditorVersion version;
    };
    EnsureFullResult ensureFullCurrentImage();

    // Full editor pixels with the current view rotation/flips for pixel output.
    // Does not depend on the view retaining a CPU source. Failure returns no pixels.
    // Saving and editing continue to use the un-oriented guarantee above.
    EnsureFullResult ensureFullOrientedCurrentImage();

    // F34 片4:首运行默认查看器引导(app 入口在 show 后调用):
    // 「不再提示」未置且从未探测过 → 记 firstRunProbeDone 并延迟探测,
    // 有待接管主格式时状态栏提示前往 帮助→设为默认看图器…。
    void scheduleAssocOnboardingHint();

    // ---- F14 片6:托盘/热键接线点(app 装配层与 E2E 调用) ----
    // `--tray-start` 静默冷启:启动三选/更新检查/关联引导统一让位
    // (设计 T9),首次呼出补跑。须在构造后、事件循环前设置。
    enum class StartupIntent { Normal, TrayStart };
    void setStartupIntent(StartupIntent intent);
    // B12 / U02:命令行带路径启动(双击图片、打开方式)且还没选过使用模式时,图片照常先显示,
    // 模式切换器下方弹一张不挡操作的提示(文件:选择模式;文件夹:推荐整理与选片;压缩包:
    // 推荐漫画与长图)。只推荐,不自动切换。
    void noteLaunchPaths(const QStringList& paths);
    // B11-03 托盘剪贴板卡「标注 / 另存为…」:剪贴板位图落成临时 PNG 打开,等这张图真正打开后
    // 再做后续动作("annotate" 进标注工作台 / "saveAs" 另存为);没有位图或没打开就什么也不做。
    void openClipboardImageThen(const QString& followUp);
    // 命令当前的快捷键文本(含用户重绑;未注册或未绑定为空)。托盘菜单显示真实绑定用。
    QString commandShortcutText(const QString& commandId) const;
    // 托盘可用性探针(装配层传 TrayController::isAvailable;E2E 注入
    // 恒 true/false)。未注入视为不可用(驻留即不可达,保守降级)。
    void setTrayAvailabilityProbe(std::function<bool()> probe);
    // 真退出:置旗标→幂等存会话→close→显式 quit(绕过 close-to-tray,
    // 文件菜单/托盘/flyout「退出」统一走此,设计 T5)。
    Q_INVOKABLE void requestQuit();
    // 「立即重启」:走与退出相同的路(未保存的编辑先提示,取消就不重启)。新进程由 app 入口
    // 在配置写盘、单实例锁释放之后启动(读 restartRequested())。
    Q_INVOKABLE void requestRestart();
    bool restartRequested() const noexcept;
    // 无感升级退出计划:后台预下载并验签就绪后,正常关闭软件时静默替换(不重启),
    // 点击状态栏「重启更新」时静默替换并自动拉起新版。返回按值捕获的退出执行器供 app 入口在锁释放后调用。
    bool hasArmedSeamlessUpdate() const noexcept;
    std::function<bool(qint64)> takeArmedSeamlessUpdateExecutor() const;
    Q_INVOKABLE void setAllowLocalSilentUpdateForTest(bool allow);
    Q_INVOKABLE QString stagedSeamlessUpdateVersionForTest() const;
    // 热键槽:可见且前台→隐入驻留(托盘不可达时退化最小化);否则呼出。
    Q_INVOKABLE void toggleMainWindowVisibility();
    // 托盘动作前置(顺序契约,二审中2):离驻留(恢复预算/动画)+ 抢前台。
    Q_INVOKABLE void leaveResidencyAndShow();
    // B4-08:截图插件的画布反馈(由 IHostUiService 转调,插件不链主窗口内部类)。
    // 截图已存进临时文件夹但没切过去:画布底部「截图已保留…」+ 打开截图 / 复制路径。
    Q_INVOKABLE void showKeptCapture(const QString& path);
    // 上一张截图还在写盘:画布底部「上一张截图正在保存，请稍候。」
    Q_INVOKABLE void showCaptureBusy();
    // B6-09 一键命令反馈(由 IHostUiService 转调):kind = busy(处理中,超过 300ms
    // 才由插件发)/ applied(已应用 …· Ctrl+Z 撤销)/ nochange(图片没有变化,
    // commandId 非空时给「重新框选」)/ clear。
    Q_INVOKABLE void showEditFeedback(const QString& kind, const QString& title,
                                      const QString& detail, const QString& commandId);
    // `--tray-start` 主实例静默启动态:不 show,仅置驻留位并广播(预算本
    // 空无需收敛动作,设计 T9)。
    void startInTrayResidency();
    bool isResident() const noexcept;
    bool residentForTest() const;

    // R1/T3.1 测试探针:白屏修复(150ms 延迟加载指示)的行为断言点。
    bool loadingStateVisibleForTest() const;   // StateView 可见且处于 Loading 态
    bool canvasHasImageForTest() const;        // 画布持有帧(旧帧保留断言)
    // F18 片3c:E2E 世代用例注入——worker 解码前人为延迟,制造「解码中
    // 关档/切图/编辑冻结」的确定性窗口。传 0 关闭。
    static void setApngDecodeDelayForTest(int ms);
    QString shownPathForTest() const;
    UsageMode usageModeForTest() const;
    QString customUsageModeIdForTest() const;
    void setDisplayProfileForTest(const janus::core::DisplayProfileInfo& profile);
    void applyDisplayColorConfigForTest();
    Q_INVOKABLE QString createCustomUsageMode(const QString& name);
    Q_INVOKABLE bool renameCustomUsageMode(const QString& id, const QString& newName);
    Q_INVOKABLE bool deleteCustomUsageMode(const QString& id);
    QList<QAction*> modeContextActionsForTest() const;
    int     shownPageForTest() const;
    bool    pagePendingForTest() const;
    // F45 multi-tab test probes & direct tab switching helpers.
    Q_INVOKABLE int     tabCountForTest() const;
    Q_INVOKABLE int     activeTabIndexForTest() const;
    Q_INVOKABLE QString tabTitleForTest(int index) const;
    Q_INVOKABLE bool    tabDirtyForTest(int index) const;
    Q_INVOKABLE bool    tabBarVisibleForTest() const;
    Q_INVOKABLE void    activateTabForTest(int index);
    Q_INVOKABLE bool    closeTabForTest(int index);

signals:
    void browseRequested();   // 文件▸浏览… 触发
    // F14 片6:驻留双向广播(三审高1)——app 层接线:true→销毁浏览窗+
    // tray.setResident+条件显图标;false→反向。enter 在 hide 前发,
    // leave 在 show 后发。
    void residencyChanged(bool resident);
    // F14 片6:设置页 ui/tray/* 变更转发(app 层 applyTrayConfig 触发器)。
    void trayConfigChanged();

public slots:
    void onActionOpen();
    void onActionFullScreen();
    void openSettingsPage(const QString& pageTitle);   // F34 片4:定页打开设置
    void onSlideshow();         // F5：启动全屏幻灯片放映
    void onScreenshotLibrary(); // 截屏专栏窗口
    void onPasteClipboard();    // 片F3：Ctrl+V 粘贴打开（位图/文件/目录/网络URL）
    void onPluginCommand(QString commandId);                  // queued from any thread
    void onDocumentEvent(QString topic, QVariantMap payload); // queued from any thread

protected:
    void showEvent(QShowEvent* e) override;
    void moveEvent(QMoveEvent* e) override;
    void closeEvent(QCloseEvent* e) override;
    void changeEvent(QEvent* e) override;   // 主题切换:重渲 qbar 矢量图标
    void resizeEvent(QResizeEvent* e) override;   // 片2:坞折叠手柄跟随重定位
    bool event(QEvent* e) override;         // DevicePixelRatioChange 重渲 qbar 图标(F16/P58)
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dragLeaveEvent(QDragLeaveEvent* e) override;   // 片4:dropzone 高亮恢复
    void dropEvent(QDropEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private slots:
    void onNewTab();             // F45: create blank tab (Ctrl+N)
    void onOpenInNewTab();       // F45: pick file/archive to open in new tab (Ctrl+Shift+N)
    void onCloseCurrentTab();    // F45: close active tab or document (Ctrl+W)
    void onCloseOtherTabs();     // F45: close all tabs except active
    void onNextTab();            // F45: switch to next tab (Ctrl+Tab)
    void onPrevTab();            // F45: switch to previous tab (Ctrl+Shift+Tab)
    void applyDeferredLoadingVisuals();   // R1/T3.1:清屏+加载指示(150ms 到期或首开立即)
    void updateViewportHint();            // R1/T2.3:喂解码视口物理像素
    void onActionOpenFolder();
    void onActionAbout();
    void onImageProperties();
    void onPluginManager();
    void onDiagnostics();   // B11-T1 版本与打开路径诊断
    void onPluginHub();         // 插件中心窗口
    void onSettings();
    void onOverlayToggled(bool on);
    void onHudToggled(bool on);
    void onPickerToggled(bool on);
    void onMagnifierToggled(bool on);   // 片G1(F04):画中画放大面板开关
    void onDirectoryChanged();
    void onSafeSaveAs();
    void onMetadataPrivacy();   // F30：无损隐私元数据擦除与 EXIF 编辑
    void onPrint();             // File ▸ 打印…
    void onShareCurrent();      // Windows Share contract
    void onOpenWithCurrent();   // Windows Shell app chooser
    void onRevealCurrentInExplorer(); // Windows Shell reveal/select
    void onSetLockScreenBackground(); // Windows personalization lock screen
    void onQuickSaveTo(const QString& suffix);   // P10：免对话框快速另存为 png/jpg/webp/tif
    void onDeleteCurrent();     // A5：删除当前图（回收站/永久按配置），导航跳最近邻
    void onRenameCurrent();     // 片F2a：F2 重命名当前文件，校验后无缝切新路径
    void onCopyToFolder();      // 片F2b：复制当前图到所选文件夹（留在原图）
    void onMoveToFolder();      // 片F2b：移动当前图到所选文件夹（切最近邻续看）
    void onCopyImage();         // 片F3：Ctrl+C 复制当前显示图（含已应用编辑）
    void onCopyFile();          // 片F3：Ctrl+Shift+C 复制当前文件 URL
    void onOpenFromUrl();       // F11：文件菜单「打开网络图片…」弹框输入 URL 后抓取
    void onFindToggle();        // Ctrl+F：显示/聚焦文件名搜索栏
    void onFindTextChanged();   // 实时过滤
    void onFindStep(int direction);   // Enter / Shift+Enter / 上一个·下一个:先开当前匹配,再在匹配间前后跳
    void onFindClose();         // Esc / 关闭按钮：清除过滤并隐藏搜索栏
    void onRecentHistory();     // P09：打开按时间分组的浏览历史对话框
    void onCommandPalette();    // Ctrl+K：唤出命令面板
    void showCommandPalette(const QString& query);   // B10-10:设置搜不到时带着查询转过来
    void onLaunchUpdateCheck(); // 片3：启动时静默检查更新（update/checkOnLaunch 开启时）
    void onManualUpdateCheck(); // B11-04:关于 ▸ 检查更新(在线更新面板从「正在检查」开始)
    void onCompare();           // 对比选片窗口
    void onDuplicateCleaner();  // F29：重复与相似图片清理窗口
    void onDualPage();          // 双页阅读窗口

    void onNavNext();
    void onNavPrev();
    void onNavFirst();
    void onNavLast();

    void onEditUndo();   // 片U1:Ctrl+Z 全局编辑撤销(快照栈)
    void onEditRedo();   // 片U1:Ctrl+Y 重做
    void onBeforeAfterToggled(bool on);   // 片F5(P24):前后对比开关(看图态叠加原图)

    void onDirectoryScanCompleted(QVariantMap payload);       // T9.2:扫描完成(queued)
    void onZoomChanged(qreal factor);

private:
    // F11:网络 URL 直接打开。校验协议(http/https/file)后惰性起 UrlImageFetcher
    // 下载→fetched 接 openPath、failed 走状态栏。返回是否实际发起抓取。
    // Q_INVOKABLE 供测试经 moc 反射直调(绕开输入框),url 为字符串(先例
    // copyCurrentTo 的 QString 缝,免在头文件引入 QUrl)。
    Q_INVOKABLE bool openImageFromUrl(const QString& url);
    // 片F2b:复制/移动执行体。菜单槽弹目录框后转调;Q_INVOKABLE 供测试经
    // moc 反射直调(绕开原生目录选择对话框)。返回是否已接受操作；
    // 移动遇到短暂文件占用时可在定时重试完成前返回 true。
    Q_INVOKABLE bool copyCurrentTo(const QString& dirPath);
    Q_INVOKABLE bool moveCurrentTo(const QString& dirPath);

    struct Impl;
    std::unique_ptr<Impl> d;
};

}  // namespace janus::ui
