# F14 托盘常驻与快速呼出(规划 P61)实现设计

状态:定稿 v4(三轮 Codex 审:一审 4高9中2低 + 二审 2高4中2低 + 三审 1高2中,
共 7高15中4低 全采纳;三审判定「修正后即可进入实现,无其他前置缺陷」) · 2026-07-19
规模预估:⭐⭐ / 2.5–3.5 天 · 外壳角色 C
设计视觉稿:`design_handoff_januspic/dc/JanusPic 托盘常驻.dc.html`

## 1. 背景与目标

规划 P61:关闭主窗口后驻留托盘,加速下次启动;托盘菜单「打开 / 粘贴图片 / 最近 / 退出」;
第二次启动直接复用驻留进程;内存占用 < 50MB。

现状核实(2026-07-19):全仓零托盘/热键/自启代码(grep 命中均为 `stray` 误报)。
可复用底座已在:

- `janus::base::SingleInstanceGuard`(A3):QLockFile 仲裁 + named pipe 投递,
  `pathsReceived(paths)` 已接 MainWindow「打开+抢前台」——**「二次启动复用驻留进程」
  天然由驻留进程持锁满足,零新码**。
- `janus::core::RecentFiles::entries()`:flyout「最近打开」数据源(路径+时间)。
- `MainWindow::pasteImageData/openPath/openImageFromUrl`:剪贴板图片落临时 PNG 再走
  常规打开的整链已在(片F3)。
- `IDocumentSession::setCacheBudget(maxBytes, maxEntryBytes)`:运行时预算调整——
  驻留期预算清零的现成通道(在飞预读完成后回填被拒,竞态闭合)。
- MainWindow 既有 `animCtrl()->pause()` 动画控制通道(F18)。
- 设置窗行式组件族(`SettingsGroup`/`JanusSwitch`)与 `wrapSettingsPage` 滚动骨架。
- 多尺寸 ICO `:/app/JanusPic.ico`(任务栏同源,托盘直接复用)。

### 目标(本轮交付)

1. **托盘常驻**:QSystemTrayIcon(复用 app ICO);右键 = 原生 QMenu(打开主窗口/
   打开图片…/打开剪贴板图片/最近打开子菜单/设置…/退出);左键 = 自绘快捷面板
   TrayFlyoutPanel(HUD 风格:品牌头部+快速操作+剪贴板轻量卡+最近3条+设置|退出)。
2. **close-to-tray**:开关开启时点 ×(含无边框自绘窗控关闭键,同走 `closeEvent`)
   隐窗驻留而非退出;驻留决策集中在可测的 **TrayLifecycleCoordinator**(§3),
   覆盖托盘不可用降级、Windows 注销放行、真退出通道三类边界;首次驻留弹一次性
   气泡提示。
3. **驻留收敛**:按 §2-T7 统一 resident memory policy 执行——**可再生缓存清空
   (预读/缩略图/浏览窗),用户工作状态保留(当前位图/撤销栈/动画帧),周期
   活动暂停(动画/预读)**;呼出对称恢复。规划「<50MB」达标口径 = 空载或纯
   浏览驻留;编辑/动画态例外,已同步标注进差距文档。
4. **开机自启**:HKCU `…\CurrentVersion\Run` 写 `"exe路径" --tray-start`;
   启用判定 = 整命令规范化后精确等价(三态模型,残留可修复/清除)。
5. **全局热键快速呼出**:RegisterHotKey(`MOD_NOREPEAT`)+消息窗 WndProc 直收,
   默认 `Ctrl+Alt+J` 切换主窗显隐。默认**关**,设置显式开启(不默抢键位)。
6. **设置「托盘与后台」页**:新页插在「常规」后;5 开关行(关窗最小化到托盘/
   开机自启动/始终显示托盘图标/快捷面板显示剪贴板图片/全局热键快速呼出)+
   托盘点击行为说明卡;自启行支持残留三态呈现。

### 非目标

- **截图**:设计稿 flyout/菜单含「截图 Ctrl+Shift+S」入口,F32 未实现——本轮
  **不放截图入口**(不置灰占位),F32 落地后自然加钮。
- **热键自定义录制 UI**:固定 `Ctrl+Alt+J`,仅开关。录制器留快捷键管理器体系。
- **「仅通知时短暂出现」图标语义**:Windows 托盘溢出区收纳由系统/用户控制,应用
  无 API 干预。开关「始终显示托盘图标」重定义为:开=启动即显示;关=仅进入后台
  驻留时显示(见 §2-T3)。
- **剪贴板持续监听/历史**:不挂常驻 `QClipboard::dataChanged`;flyout 弹出时仅
  formats 轻探(§2-T4)。
- **flyout 剪贴板缩略图预览**:一审中8——`imageData()` 在 RDP/延迟渲染下是
  无界阻塞+大内存峰值,弹出路径绝不取像素;卡片降级为轻量文字卡。视觉稿的
  缩略图+尺寸行舍弃(稳健优先,视觉稿同步更正)。
- **flyout 最近项真缩略图**:首版按设计稿渐变色块占位(零解码零卡顿)。
- **非 Windows 托盘适配**:自启/热键 Win-only(`#ifdef Q_OS_WIN`);托盘/flyout 用
  Qt 跨平台 API 但仅在 Windows 验证。
- 卸载清理(无仓内安装器;设置页三态「清除」动作即手动清理通道)。

## 2. 方案与取舍

### T1 flyout 载体:Qt::Popup 自绘窗(选,一审改) vs Tool+失活关闭 vs QMenu 定制

- **QMenu 定制**:富内容靠 QWidgetAction 拼,悬停/键盘语义别扭;淘汰。
- **Tool + activateWindow + WindowDeactivate 关闭**(v1 方案):一审高3 否决——
  Windows 下应用非前台时 `activateWindow()` **不保证成功**(前台锁),激活失败则
  永无 WindowDeactivate,面板要么关不掉要么弹不出;淘汰。
- **Qt::Popup 自绘窗(推荐)**:`Qt::Popup | FramelessWindowHint` +
  `WA_TranslucentBackground` 自绘圆角 HUD。**关闭不依赖激活成败**:Popup 由 Qt
  接管鼠标 grab,点面板外自动 close(QMenu/QComboBox 下拉同型,托盘场景 QMenu
  原生用法即 `setContextMenu`,机制已被亿级验证);Esc 走 Popup 键盘 grab 自关。
  规避经典二坑:
  - **首次释放自灭**:`QSystemTrayIcon::activated(Trigger)` 在完整 click
    (press+release)后才回调,release 不会落在刚弹出的 Popup 上;再以
    `QTimer::singleShot(0)` 出了托盘回调栈才 show(一审建议),彻底断开嵌套。
  - **前台权限**(二审中4 收紧):show 前对面板 HWND 调 `SetForegroundWindow`
    并**检查返回值**——Popup 的鼠标 grab 在 Windows 上并非与前台完全解耦
    (非前台进程点击「应用外」可能收不到,点外自动关会失效)。失败时:照常
    弹出(内容仍可交互)+ 记日志 + 依赖两层兜底(15s 无交互自动收起;再次
    点击托盘 toggle-off)。不做全局鼠标 hook 级降级(过度工程),真机清单
    专列「前台授权失败/grab 失败」验证项。
  - **再次点击切换**(二审低2 latch,三审中1 因果化):点托盘图标瞬间 Popup
    因点外先自隐,随后 activated(Trigger) 到达。latch 须识别**因果**而非仅
    时序:`hideEvent` 里仅当「非程序化隐藏」(Esc 的 keyPressEvent 与动作
    信号触发的显式 hide() 均先置 suppress 旗,不算)**且** `QCursor::pos()`
    落在最近一次 popupAt 的托盘图标矩形内(=这次隐藏正是托盘按下所致)才置
    一次性 latch;Trigger 到达时 latch 在场 → 消费且不重弹(toggle-off),
    否则弹出。latch 2s 过期仅作 Trigger 丢失的防吞兜底,不承担契约(任意
    时长按住释放均正确 toggle-off;Esc/超时关闭后立刻再点托盘则正常重弹,
    不被误吞)。
  - **兜底**:面板可见期挂 15s 无交互自动收起计时器(防 grab 异常残留);
    **此模型的最终验收是真机手测清单**(§5),offscreen 测不出焦点竞态,
    不以单测绿误判闭合(一审高3)。
  - 定位见 §2-T8(多屏)。

### T2 全局热键:消息窗 WndProc 直收(选,一审改) vs QAbstractNativeEventFilter

RegisterHotKey 绑定 `CreateWindowExW(HWND_MESSAGE)` 消息窗(零 QWidget 依赖,
进 base;F32 截图热键将复用)。**收取点选消息窗自身 WndProc,不用 Qt native
event filter**:

- 曾核实 Qt 6.10.1 `qeventdispatcher_win.cpp:550` 对泵出消息先过
  `filterNativeEvent("windows_generic_MSG")`——正常泵下过滤器可行;但一审中2
  指出**嵌套消息泵**(原生文件对话框、菜单模态循环等自带 GetMessage/
  DispatchMessage)不经 Qt 泵,过滤器收不到,热键静默丢失。WM_HOTKEY 的
  `MSG.hwnd` 指向注册窗,任何泵 Dispatch 后**最终必达该窗 WndProc**——WndProc
  是唯一全路径收敛点。
- WndProc 内不直接执行业务:`QMetaObject::invokeMethod(manager, …,
  Qt::QueuedConnection)` 转投 GUI 事件循环再 emit `hotkeyPressed(id)`——嵌套泵
  上下文里同步操作窗口(show/hide)有重入险,排队后在干净栈执行。
- 注册契约(一审中4):`MOD_NOREPEAT` 默认并入(长按不连发);同 id 重复注册
  = 先 Unregister 再 Register(幂等更新);析构注销全部 id + DestroyWindow。
- 备选「借 MainWindow winId」维持淘汰(生命周期耦合,无边框重建失注册)。

### T3 「始终显示托盘图标」语义:常显/仅驻留显(选) vs 忠实设计稿副文

设计稿副文「关闭则仅在有通知时短暂出现」在 Win11 溢出区模型下应用侧不可实现
(收纳与否是系统设置)。重定义为可实现且自洽的两态:
**开(默认)= 应用启动即显示图标;关 = 仅后台驻留期间显示**(驻留时必须可见,
否则进程不可达)。设置行副文随之改写,视觉稿该行文案在实现时更正。

### T4 剪贴板卡:弹出仅 formats 轻探(选,一审收紧) vs 弹出取像素 vs 常驻监听

- 常驻 `dataChanged` 监听:OLE 延迟渲染取数阻塞 UI(片F3a 教训)+空转;淘汰。
- 弹出时 `imageData()` 取像素渲染缩略卡(v1):一审中8 否决——RDP 剪贴板/延迟
  渲染提供方卡死时是**无界 GUI 阻塞**,超大位图还会瞬时分配完整像素;淘汰。
- **弹出仅轻探(推荐)**:flyout 弹出时只查 `mimeData()->hasImage()`(formats
  列表查询,不触数据渲染);真值显示轻量卡「剪贴板中有图片 · [打开]」(图标+
  文字,无缩略图无尺寸行)。**取像素只发生在用户点「打开」**——复用主窗既有
  粘贴链(显式动作,阻塞可接受,与 Ctrl+V 同风险面)。
  开关「快捷面板显示剪贴板图片」= 关时连轻探都不做(卡恒隐)。

### T5 退出状态机:TrayLifecycleCoordinator 集中决策(选,一审重构) vs closeEvent 内联旗标

close-to-tray 需要 `setQuitOnLastWindowClosed(false)`,由此**一切「该退没退」都
成为不可达进程事故**。一审高1/高2 暴露 v1 内联旗标两处死角(降级分支 accept 后
无人 quit;Windows 注销被 ignore 拖死)。重构为可单测的纯决策核心:

```cpp
// ui/src/TrayLifecycleCoordinator.h(内部类;QObject 纯逻辑,零窗口依赖)
class TrayLifecycleCoordinator final : public QObject {
    Q_OBJECT
public:
    struct Inputs {           // closeEvent 时刻的环境快照,全部由调用方注入
        bool closeToTraySetting = false;
        bool trayAvailable     = false;
        bool quitRequested     = false;   // requestQuit 已置
        bool savingSession     = false;   // qApp->isSavingSession()
    };
    enum class Decision { EnterResidency, QuitNow };
    static Decision decideOnClose(const Inputs& in);
    // 驻留能力 = 设置开 ∧ 托盘可用;quitOnLastWindowClosed 取其反(见下)。
    static bool effectiveResidencyCapable(bool setting, bool trayAvailable);
};
```

- `decideOnClose`:`quitRequested || savingSession || !closeToTraySetting ||
  !trayAvailable` → **QuitNow**;否则 EnterResidency。真值表全枚举单测。
- **QuitNow 路径显式退出**(一审高1):closeEvent 中 accept 后若
  `quitOnLastWindowClosed==false` 则 `QTimer::singleShot(0, qApp, &QCoreApplication::quit)`
  ——不依赖隐式退出,降级(托盘不可用)与注销双分支都走到。
- `quitOnLastWindowClosed` 按 **effectiveResidencyCapable** 计算并随设置/可用性
  变化同步(一审高1 备选并入:能力而非单纯设置值)。
- **Windows 注销/关机**(一审高2,二审中1 修正):`decideOnClose` 收
  `savingSession` 直接 QuitNow——`isSavingSession()` 在信号发出及其后的
  session-managed 关窗期间保持为真,此输入已足。另 connect
  `QGuiApplication::commitDataRequest`(DirectConnection)→ **仅**幂等
  `saveWindowSession()`,**不置 quitRequested**(注销可被取消,置了会把此后
  普通关窗永久污染成真退出;quitRequested 严格限定为用户显式退出)。注销不
  保证 `app.exec()` 之后的代码执行,保存必须在信号内完成。测试补「commit 后
  模拟取消,再普通 close → EnterResidency」。
- `requestQuit()`(MainWindow,Q_INVOKABLE):置 quitRequested → 幂等保存会话 →
  `close()` → `qApp->quit()`。「文件→退出」quitAct 改连此;托盘/flyout「退出」同。
- 备选「closeEvent 内联旗标」淘汰:边界组合(4 输入)内联即散弹,一审已证
  两处漏;集中决策 + 真值表单测是唯一能审计的形态。

### T6 自启注册:QSettings 注册表后端 + 三态模型(一审强化) vs 直调 Win32

`QSettings(R"(HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run)",
QSettings::NativeFormat)` 读写值 `JanusPic`。**可测缝**:构造收 QSettings 工厂
(缺省产上述 NativeFormat;单测注入临时 ini;另有 Windows-only 集成测试注入
`HKCU\Software\JanusPicTest\Run` 临时子键验 NativeFormat 真回环后自删,永不碰
真 Run 键——一审低1)。

- 写值:`"C:\…\JanusPic.exe" --tray-start`(引号防空格路径)。
- **启用判定 = 整命令精确等价**(一审中5):`normalize(现值) ==
  normalize(buildCommand(当前 exe))`——仅 exe 匹配但缺 `--tray-start` 或带
  其它参数均不算 EnabledHere(设置态=实际启动行为)。
- **三态**(一审中6):`Absent / EnabledHere / StaleOrForeign`(值存在但命令
  不等价——挪目录残留/别的写入者)。UI:StaleOrForeign 时开关呈 off + 副文
  「检测到旧安装的自启残留」+ 行尾「清除」次级小钮(删值);开关直接打开则
  覆写为当前命令(修复即启用)。
- 路径比较归一化(一审中6):`QDir::cleanPath` + 反斜杠统一 + Windows 大小写
  不敏感比较;参数部分精确匹配。
- 开关状态以注册表为唯一真源,不落 config 镜像(防双源分叉;设置页每次进入现读)。
- `setEnabled(true)` 写后回读校验,失败(组策略锁)返回 false → 开关回弹+行内提示。

### T7 驻留收敛:统一 resident memory policy(二审高2 重构) vs 逐点补丁

一审高4 否决「仅 clear 一次」;二审高2 进一步指出 FrameCache 之外还有四个
大内存所有者(撤销栈 512MB/主窗缩略条 512 项/APNG 全帧序列/浏览窗网格缓存)。
产品策略定为一条清晰红线:**「可再生缓存」收敛,「用户工作状态」保留**——
托盘常驻的用户预期是「回来时一切如初」,静默丢撤销历史/动画进度是比内存
数字更差的产品行为;缓存则丢了可无感重建。

| 对象 | 类别 | 驻留动作 | 恢复动作 |
|---|---|---|---|
| FrameCache 预读帧 | 可再生 | `setCacheBudget(0,0)`(实义:钳至 1KB 预算 = **立即全清** + 单帧>1KB 回填全拒——在飞预读完成后回填被拒,竞态闭合,不依赖任务可取消) | 按 perf 配置值恢复预算 |
| 主窗缩略条缓存(ThumbnailModel ≤512 像素图) | 可再生 | 清缓存 + 在飞加载按既有代际守卫失效(呼出后可见项重拉) | 无需显式动作(惰性回填) |
| FileBrowserWindow(含网格像素缓存) | 可再生 | **销毁**(main.cpp `browser.reset()`,经 MainWindow `residencyChanged(true)` 信号编排,§3;本就惰性建,重建无感) | 下次「浏览…」惰性重建 |
| 当前文档位图 | 用户状态 | 保留(呼出秒显是核心价值) | — |
| 编辑撤销栈(EditUndoStack) | 用户状态 | 保留(静默丢历史=数据损失体验) | — |
| 动画帧序列(FrameSequencePlayer m_seq / QMovie CacheAll) | 用户状态 | 保留帧,`pause()` 停计时器(CPU 归零) | 驻留前在播则恢复播放 |
| 次级顶层窗(放映/对比等) | 会话 | 可见者逐一 `close()`(走各自既有关闭语义) | 用户按需重开 |

**enterResidency**(closeEvent 决策 EnterResidency 后,`m_resident` 幂等护):
发 `residencyChanged(true)`(app 层:销毁浏览窗+托盘 setResident+条件显图标,
§3 接线表)→ 关可见次级窗 → 预算钳零 →
清缩略条缓存 → 动画 pause(记播放态)→ 主窗 `hide()` → 首次气泡(记名一次)。

**leaveResidency**(呼出;同幂等护):恢复预算 → 动画按快照恢复 →
show+raise+activate。触发面见 §4 片6 动作顺序映射。

**<50MB 口径**(随定稿写入差距文档,一审高4/二审高2):达标条件 = **空载或
纯浏览(无编辑/非动画)驻留**;编辑撤销栈与动画帧序列属用户状态例外,超大
当前图(亿像素级)必超。不设硬门,真机以任务管理器抽查空载驻留值。

### T8 flyout 多屏定位(一审中9 补,二审低1 收紧)

`popupAt(trayRect)`:目标屏回退链 = `screenAt(trayRect.center())` →(null,
含 trayRect 合法但坐标在已拔除屏)`screenAt(QCursor::pos())` → `primaryScreen()`
→ 仍 null 则**不弹出**(日志)。选定屏后按 trayRect 靠近 `availableGeometry`
哪条边判定任务栏方位(底/顶/左/右),面板弹向可用区内侧;最终整体夹取进该屏
availableGeometry(跨屏 DPI 差异由 Qt per-screen 几何承接)。

### T9 `--tray-start` 静默冷启(一审中7 + 二审高1)

- **压制启动期活动**(二审高1 + 三审中2 扩面):`--tray-start` 下三类启动期
  活动会击穿静默,统一按 `startupIntent==TrayStart` 让位:
  1. **启动三选**(restore/blank/folder,MainWindow 构造尾 `singleShot(0)`):
     restore 会后台解码上次图片——复用既有 `if (m_startupOpenRequested) return`
     让位缝,新增 `MainWindow::setStartupIntent(StartupIntent::TrayStart)`
     (main.cpp 于构造后、exec 前调)同点让位,restore/folder 分支整体跳过。
  2. **启动更新检查**(`singleShot(3000, onLaunchUpdateCheck)`):用户开启
     checkOnLaunch 时发现新版会从隐藏进程弹 QMessageBox(孤儿模态)——
     TrayStart 下挂起,**首次 leaveResidency 时补跑一次**(常驻进程可能数日
     不呼出,更新提示随呼出到达是正确产品时序)。
  3. **首运行关联引导**(main.cpp `scheduleAssocOnboardingHint`):同上挂起,
     首次呼出补跑。
  E2E:`startupMode=restore` 与 `folder` 各测一次断言零 `document open`/零
  目录扫描;checkOnLaunch=true 下断言启动零 UpdateChecker,首次呼出恰一次。
- 主实例路径:`--tray-start` 且托盘可用 → 不 `window.show()`,置驻留态
  (`m_resident=true` + 托盘图标可见;预算本空,无需收敛动作);托盘不可用 →
  照常显窗+启动三选照常(防不可达,intent 降级为 Normal)。
- **已有主实例**:本次带 `--tray-start` 且 cliPaths 为空 → **直接静默退出**,
  不得 `sendToPrimary({})`(空投递=激活窗口,违背静默语义);带路径则照常转投
  (用户显式开图优先)。

## 3. 关键接口与类边界

### base(可测核心,无 UI 依赖)

```cpp
// base/include/janus/base/AutostartManager.h
class JANUS_BASE_API AutostartManager {
public:
    using SettingsFactory = std::function<std::unique_ptr<QSettings>()>;
    enum class Status { Absent, EnabledHere, StaleOrForeign };
    AutostartManager(QString valueName, QString appPath,
                     SettingsFactory factory = {});   // 缺省=HKCU Run NativeFormat
    Status status() const;               // 三态(§2-T6)
    bool   isEnabled() const;            // == EnabledHere(便捷)
    bool   setEnabled(bool on);          // 写/删值;写后回读校验,失败 false
    bool   clearStaleEntry();            // StaleOrForeign 显式清除(删值)
    QString registeredCommand() const;   // 现值原文(诊断/测试)
    static QString buildCommand(const QString& exePath);   // "exe" --tray-start
    static bool commandsEquivalent(const QString& a, const QString& b);
        // 归一化整命令比较:引号解包/cleanPath/分隔符/大小写不敏感(exe 部分)
};

// base/include/janus/base/GlobalHotkeyManager.h
class JANUS_BASE_API GlobalHotkeyManager : public QObject {
    Q_OBJECT
public:
    explicit GlobalHotkeyManager(QObject* parent = nullptr);
    ~GlobalHotkeyManager() override;   // 注销全部 id + DestroyWindow
    // MOD_NOREPEAT 默认并入;同 id 已注册→先注销再注册(幂等更新);
    // 键被他程序占用返回 false。消息窗惰性创建(HWND_MESSAGE)。
    bool registerHotkey(int id, quint32 vk, quint32 modifiers);
    void unregisterHotkey(int id);
    quintptr messageWindowForTest() const;   // HWND(集成测试 PostMessageW 目标)
signals:
    void hotkeyPressed(int id);
private:
    // 静态 WndProc 收 WM_HOTKEY → invokeMethod(QueuedConnection) 转 GUI 循环
    // emit(嵌套泵下同步操作窗口有重入险,§2-T2);其余消息 DefWindowProc。
};
```

### ui(视图与胶水,均内部类不导出)

```cpp
// ui/src/TrayLifecycleCoordinator.h — 驻留/退出纯决策(§2-T5,真值表单测)
// decideOnClose(Inputs) / effectiveResidencyCapable(...)

// ui/src/TrayFlyoutPanel.h — 纯呈现:数据 setter 注入,动作信号外发
class TrayFlyoutPanel final : public QWidget {
    Q_OBJECT
public:
    struct RecentItem { QString path; QString title; QString subtitle; int seed; };
    void setRecents(const QVector<RecentItem>& items);   // ≤3 行,色块占位缩略
    void setClipboardAvailable(bool hasImage);   // 轻量卡显隐(§2-T4,无像素)
    void setStatusLine(const QString& text);     // 「后台运行中 · 2.0.0」
    void popupAt(const QRect& trayIconGeometry); // §2-T8 多屏定位;Popup show
signals:
    void openImageRequested();
    void clipboardOpenRequested();
    void recentActivated(const QString& path);
    void settingsRequested();
    void quitRequested();
protected:
    void keyPressEvent(QKeyEvent*) override;   // Esc → hide(Popup 键盘 grab)
    void hideEvent(QHideEvent*) override;      // 置一次性 latch(toggle 抑制,1s 过期)
    void paintEvent(QPaintEvent*) override;    // HUD 圆角自绘
};

// ui/src/TrayController.h — 托盘胶水:QSystemTrayIcon+右键 QMenu+flyout 装配;
// 不触 MainWindow(接线在片6)。
class TrayController final : public QObject {
    Q_OBJECT
public:
    using AvailabilityProbe = std::function<bool()>;   // 一审低2:构造注入,
    TrayController(janus::base::IConfigStore* config,  // 缺省=isSystemTrayAvailable
                   janus::core::RecentFiles* recents,
                   AvailabilityProbe probe = {}, QObject* parent = nullptr);
    bool isAvailable() const;                 // 即 probe()
    void setIconVisible(bool visible);
    void setResident(bool resident);          // tooltip/flyout 状态行文案切换
    void showFirstResidencyBalloonOnce();     // config 记名,仅一次
    Q_INVOKABLE void onActivated(int reason); // Trigger→flyout toggle;测试直调
    TrayFlyoutPanel* flyoutForTest();
signals:  // openMainRequested / openImageRequested / clipboardOpenRequested /
          // recentActivated(path) / settingsRequested / quitRequested
};
```

### MainWindow / main.cpp 改造点(片6)

- `closeEvent`:快照 Inputs → `decideOnClose` → EnterResidency(§2-T7 流程+
  ignore)或 QuitNow(saveWindowSession + accept + 显式 quit,§2-T5)。
- 新 `Q_INVOKABLE requestQuit()` / `enterResidency()` / `leaveResidency()`
  (二者 `m_resident` 幂等护,防重复 enter 覆盖播放态快照)/
  `toggleMainWindowVisibility()`(热键槽:可见且前台→驻留;否则呼出)/
  `setStartupIntent()`(§2-T9)。
- 新信号 `residencyChanged(bool resident)`(三审高1 统一双向接线,吸收二审
  中3 的 enteringResidency):enter 在 `hide()` 前发 true,leave 在 `show()`
  后发 false。**main.cpp 接线表**:
  - true → `browser.reset()`(销毁浏览窗,二审中3)+ `tray.setResident(true)`
    + 若 `!alwaysShowIcon` → `tray.setIconVisible(true)`(**驻留期图标必须
    可见,否则不可达进程**——「仅驻留时显示」语义的接线闭环);
  - false → `tray.setResident(false)` + 若 `!alwaysShowIcon` →
    `tray.setIconVisible(false)`。
  E2E 补 `alwaysShowIcon=false` 的进入/离开双向图标可见性断言。
- quitAct 改连 `requestQuit`;connect `commitDataRequest`(Direct)仅幂等保存。
- **托盘动作顺序契约**(二审中2,片6 统一映射):打开图片/剪贴板/最近项/
  设置 → 先隐 flyout,再 `leaveResidency()`,后执行动作(设置对话框 exec 会
  恢复正常预算,必须先离驻留,防隐窗态被击穿);`pathsReceived` → 先 leave
  再逐项打开;退出 → 直接 `requestQuit()`(不 leave,不闪窗)。
- main.cpp:解析并剔除 `--tray-start`(§2-T9 次实例静默退出);装配
  TrayController 六信号(按上述顺序契约);GlobalHotkeyManager 注册(设置开
  且失败→日志+状态栏);`applyTrayConfig()` 随设置变更同步
  quitOnLastWindowClosed(按 effectiveResidencyCapable)/图标显隐/热键注销重注。

### 配置键(`ui/tray/*`)

`closeToTray`(默认 false)/`alwaysShowIcon`(默认 true)/`clipboardCard`
(默认 true)/`hotkeyEnabled`(默认 false)/`balloonShown`(内部一次性)。
自启不落键(注册表为真源,§2-T6)。

## 4. 分片计划(每片可独立提交,TDD;一审拆片5)

- **片1 base 双件**:`AutostartManager` + `GlobalHotkeyManager` + 单测。
  自启:命令拼装/引号/`commandsEquivalent` 归一化矩阵/三态判定(ini 注入)/
  清除残留;**Windows 集成测试**:临时 HKCU 子键 NativeFormat 回环(一审低1)。
  热键:真注册成败(冷门键+同键幂等重注册+MOD_NOREPEAT 并入验证)、
  **PostMessageW(messageWindowForTest(), WM_HOTKEY, id, …) + QSignalSpy::wait
  全链路集成测试**(一审中3:真消息泵路径,非手喂)、析构注销+窗销毁。
- **片2 TrayFlyoutPanel**:自绘面板全件 + 单测(offscreen:行渲染/轻量卡显隐/
  五信号/Esc 隐/多屏 popupAt 夹取几何——注入假 trayRect 与屏几何断言落点)。
  不接托盘。Popup 焦点竞态明确留真机清单(§5)。
- **片3 TrayController**:图标+右键菜单+flyout 装配 + 单测(availability probe
  注入、onActivated toggle 语义〔latch 消费/Esc 后不误吞〕、菜单项信号、气泡一次性、
  驻留态文案)。不接主窗。
- **片4 设置页**:SettingsDialog 新页「托盘与后台」5 行 + 说明卡 + 单测
  (开关落键/自启行三态呈现〔注入 manager〕/失败回弹/StaleOrForeign 清除钮)。
- **片5 TrayLifecycleCoordinator**:决策核心 + 真值表全枚举单测(4 输入 16 组合
  逐一断言;savingSession/托盘不可用/quitRequested 优先级)。
- **片6 接通 + E2E**:MainWindow/main.cpp 全装配(含动作顺序契约与
  residencyChanged 双向编排)。E2E(MainWindowTrayTest):close-to-tray on+
  probe(true)→close→隐而未亡+预算钳零+缩略条缓存清+动画暂停+
  residencyChanged(true) 发射→pathsReceived→复显+预算恢复+动画按快照恢复+
  residencyChanged(false);`alwaysShowIcon=false` 进/出驻留图标可见性双向
  (三审高1);quitAct→真退;
  probe(false)→close 即退(降级显式 quit);savingSession 快照→QuitNow;
  commit 后模拟注销取消再 close→仍 EnterResidency(二审中1);热键槽切换;
  `--tray-start`:参数剔除不误入 openImage + **startupMode=restore 与 folder
  双模式断言零 open/零扫描**(二审高1);重复 enterResidency 幂等(播放态
  快照不被覆盖);托盘「设置」动作先 leave 再弹(预算不被隐窗态击穿)。

## 5. 测试计划(离线化缝 + 真机清单)

- **注册表**:单测 ini 注入;集成测试仅碰 `HKCU\Software\JanusPicTest\*` 临时
  子键(测后删),永不碰真 Run 键。
- **热键全链路**:PostMessageW 到真消息窗 + QSignalSpy::wait——覆盖窗创建/
  WndProc/queued 转发整链(一审中3);RegisterHotKey 真注册(offscreen 不影响
  Win32 层)。真按键唤醒 + 原生文件对话框嵌套泵下热键(§2-T2 核心收益)入
  真机清单。
- **托盘可用性**:probe 注入(恒 true/false)测双分支;offscreen 下
  QSystemTrayIcon 构造/show 是安全 no-op。**probe(true) 只能测分支逻辑,
  不证明托盘真可达**——图标可见性/气泡/左键 flyout 焦点竞态入真机清单。
- **左键激活**:`onActivated(Trigger)` Q_INVOKABLE 直调(绕真托盘)。
- **剪贴板**:offscreen QClipboard::setImage 可用,轻探路径全真测;确认弹出
  路径**零 imageData() 调用**(用 QMimeData 子类打点断言不触 retrieveData)。
- **驻留收敛**:E2E 断言 setCacheBudget(0,0) 生效(session 预算查询/预读回填
  被拒)+动画 pause 被调+浏览窗隐。
- **真机手测清单**(片6 收尾必过,不以 offscreen 绿替代):托盘图标显隐两态、
  左键 flyout 弹/点外关/Esc 关/再点 toggle(含任意时长按住释放不重弹、
  Esc 后立即再点托盘正常重弹)、`alwaysShowIcon=false` 驻留图标出没、
  前台被他程序占用时点托盘、**SetForegroundWindow 返回失败场景的点外关闭降级**
  (二审中4)、右键菜单全项、气泡首次、热键呼出/隐藏/**原生文件对话框开着时
  热键**、注销 Windows 不被拖(事件查看器无强杀)+**注销取消后普通关窗仍驻留**、
  `--tray-start` 冷启静默(restore 配置下任务管理器无解码 CPU/内存爬升)、
  二次启动复用驻留进程、副屏/垂直任务栏 flyout 落点、空载驻留内存任务管理器
  抽查(<50MB 口径)。
- GUI 系 test exe 手跑三件套照旧(PATH+Qt bin、`QT_QPA_PLATFORM=offscreen`、
  `QT_PLUGIN_PATH`;`-o 文件,txt` 取报告)。

## 6. 风险与安全

1. **进程不可达**(最高风):QuitNow 路径**显式 quit**(qOLWC=false 下 accept
   不再依赖隐式退出,一审高1);托盘不可用降级、`--tray-start` 回落显窗、
   次实例静默退出三向闭合;E2E 双向断言。
2. **Windows 注销/关机**(一审高2/二审中1):savingSession→QuitNow +
   commitDataRequest 内仅幂等保存(不置 quitRequested,防注销取消后普通关窗
   被污染成真退);真机验注销不被拖 + 取消注销后驻留仍正常。
3. **热键侵入/残留**:默认关;MOD_NOREPEAT 防连发;失败仅日志+设置行提示不
   轰炸;固定 id 常量(<0xC000),析构对称注销+DestroyWindow;WndProc 收敛
   覆盖嵌套泵(一审中2)。
4. **注册表**(一审中5/中6):三态防残留误报;整命令等价防「显示已启用实则
   弹窗启动」;归一化防大小写/分隔符误判;写后回读防组策略静默失败;仅写
   HKCU 自值,路径来自 applicationFilePath 无用户输入,引号防空格劫持。
5. **OLE 剪贴板**(一审中8):弹出路径零像素读取(formats 轻探),取数据仅在
   用户显式「打开」;测试打点断言不触 retrieveData。
6. **flyout 焦点竞态**(一审高3):Popup grab 关闭模型不依赖激活;真机清单
   收口,offscreen 绿不算数。
7. **驻留收敛**(一审高4/二审高1高2):统一 policy 表(§2-T7)覆盖五个内存
   所有者;预算钳零拒在飞回填;缩略条清+代际失效;浏览窗销毁;
   `--tray-start` 压制启动三选(restore 后台解码击穿静默);<50MB 达标口径
   (空载/纯浏览)显式修订入差距文档。
8. **单实例关闭 + 托盘开启**:多进程各自托盘,不崩不抢(锁仲裁隔离);设置
   副文提示「配合单实例体验最佳」,不强制绑定。
9. **驻留期间几何漂移**:requestQuit/commitData 幂等保存,不依赖 closeEvent
   是否走到。
10. **气泡骚扰**:仅首次一条(config 记名);系统通知助手压制不补偿。
11. **ABI**:base 新增两导出头 → 依赖 base 的 exe 全重编(全量 build 质量门,
    见记忆 stale-exe-abi-after-header-change)。

## 7. 与既有子系统的交互面(审查清单)

- SingleInstanceGuard:零改动;驻留进程即主实例,pathsReceived 既有连接生效;
  `--tray-start` 次实例静默退出是 main.cpp 调用侧语义(§2-T9),协议不动。
- RecentFiles:只读 entries();flyout 弹出现读,不缓存。
- IDocumentSession:仅调既有 setCacheBudget;不加接口不动 ABI。
- FrameCache:enterResidency 经预算清零逐出;不改容量策略。
- 动画(F18):复用 animCtrl() pause/play;驻留前播放态记忆在 MainWindow。
- FileBrowserWindow:驻留时经 `residencyChanged(true)` 信号由 app 层 `browser.reset()`
  **销毁**(二审中3:unique_ptr 在 main.cpp,MainWindow 无访问权;销毁同时
  释放网格像素缓存,惰性重建无感);不改其 WA_QuitOnClose。
- SettingsDialog:新增页遵循 addPage/SettingsGroup/wrapSettingsPage 惯例;
  设置搜索(applyFilter)自动覆盖新页行。
- 主题:flyout HUD 用主题令牌画(暗/亮随 ThemeService),托盘 QMenu 原生。
