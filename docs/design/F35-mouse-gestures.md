# F35 鼠标手势实现设计(规划外 · Tier 1 补遗)

状态:定稿 v4(三轮 Codex 审:一审 2高5中3低 + 二审 1高3中 + 三审 2中,
共 3高10中3低 全采纳;三审两项为文档口径与右键双击语义,已修正收口) · 2026-07-19
规模预估:⭐⭐ / 2.5–3.5 天 · 无新依赖
设计视觉稿:`design_handoff_januspic/dc/JanusPic 鼠标手势.dc.html`

## 1. 背景与目标

差距清单 F35:2345看图王/XnView 均有(右键拖拽翻页/缩放),老用户肌肉记忆。
事件层手势识别自研小型状态机 + 动作派发。

现状核实(2026-07-19):全仓零手势代码。相关现状:

- `ImageView` 鼠标事件:左键已被裁剪/对比分界/取色/平移瓜分;**右键与中键
  完全空闲**(落 QGraphicsView 基类)。右键菜单走
  `Qt::CustomContextMenu`(MainWindow.cpp:775 connect
  `customContextMenuRequested` 弹 QMenu)——QContextMenuEvent 由 Qt 在右键
  release 后合成派发,与 press/move/release 的消费独立,拦截点明确。
- 命令面板(Ctrl+K)从**菜单栏扫 QAction** 合成条目(`buildPaletteCommands`
  → `collectCommandsFromMenuBar`),内建动作**没有**稳定注册的
  CommandRegistry id——手势映射不能存这种合成 id(见 §2-T2)。
- 设置窗页式骨架(F14 刚扩过)、`SegmentedControl`/`JanusSwitch`/
  `SettingsGroup` 组件族、`trayConfigChanged` 式「设置变更信号→装配层即时
  应用」范式全部现成。
- viewport 覆盖件先例:`QRubberBand`(裁剪)、`MagnifierPanel`、
  FloatToolbar/FullScreenBar 的 HUD 配色常量族。

### 目标(本轮交付)

1. **识别核心**:右键(或中键,可配)按住拖拽 → 4 方向(U/D/L/R)序列识别
   (锚点距离阈值 + 连续同向折叠,设计稿算法),三档灵敏度(低64/中40/高26 px)。
2. **默认映射 7 条**(设计稿):R=下一张,L=上一张,U=放大,D=缩小,
   DR=关闭图片,UD=刷新重载,RU=顺时针旋转。
   **refresh 语义定案**(二审中3):无现成重载槽,直接再 open 会命中帧缓存
   不重解——守卫函数 `refreshCurrentDocumentGuarded()` 走
   `invalidate(path) + close + open(path)` 链(IDocumentSession 注释的正规
   通道);**多页图刷新后回第 1 页**(文件被外部改写后页数可能已变,保守
   正确);archive 上下文 no-op + 日志(临时抽取页无重载语义)。测试:多页
   TIFF 改写后 refresh → 重解且 page 0。
3. **可视反馈**:拖拽全程青→品红渐变轨迹 + 底部实时 HUD(方向箭头序列 +
   将执行动作名/「未识别手势」)+ 松手匹配时中心确认 pop(1.1s 自隐)+
   轨迹淡出。
4. **右键菜单共存**:移动 < 静态阈值(8px)的右键点击 = 原上下文菜单照常;
   达手势阈值后本次右键的 ContextMenu 事件被吃掉。
5. **设置「鼠标手势」页**:总开关 / 触发键(右键|中键)/ 灵敏度(低中高)/
   映射列表(箭头徽章 + 动作名 + 删除)/ 录制对话框(画板 + 实时识别 +
   动作下拉 + 保存)/ 恢复默认映射。
6. **动作派发**:内置动作目录(枚举字符串),经 **queued** 派发防手势栈内
   销毁视图(§6-2)。

### 非目标

- **对角线方向**(8 向):设计稿即 4 向;4 向 + 序列组合表达力已够,8 向
  误判率陡增。
- **CommandRegistry 通用命令绑定**(任意插件命令做手势动作):内建动作无
  稳定 id(§2-T2),首版内置动作目录;后续若内建命令注册化再扩
  `command:<id>` 变体,存储格式已预留前缀语义。
- **手势穿透到浏览窗/放映窗**:仅主看图窗画布(ImageView);其它窗各有
  交互语义,不横切。
- **左键手势**:左键交互已饱和(平移/裁剪/对比/取色),不碰。
- **按住中途 Esc 取消**:release 即终(轨迹淡出),不加取消键。
- **笔迹形状识别**(圆圈/勾):方向序列足够,不做曲线模板匹配。

## 2. 方案与取舍

### T1 识别算法:锚点阈值 + 同向折叠 + 轴向迟滞(一审中4 补) vs 逐点向量投票

设计稿 `recognize()` 算法移植并加固:维护锚点,新点距锚点 ≥ minSegPx 才
判向,与序列尾同向则折叠(只推进锚点),异向入列。
- **轴向迟滞**(一审中4):裸 `|dx|>|dy|` 在 45° 附近来回翻转——近东北直线
  会被判成 `RU`(误触发默认「旋转」),东南直线成 `DR`(误「关闭」)。修:
  段方向为水平时,判垂直需 `|dy| ≥ 1.3×|dx|`(反之对称);**同轴反向**
  (R→L/U→D)无迟滞(符号明确反转,不存在歧义)。首段(序列空)无迟滞按
  主轴判。近 45° 直线由此保持首判方向不震荡。
- 优点:天然抗抖(小于阈值的抖动不产生方向)、迟滞吸收斜向漂移、实现
  ~30 行可穷举测试。
- 备选「逐点方向投票 + 平滑窗」淘汰:参数多(窗宽/票数阈)、对慢速拖拽
  敏感,收益为零。
- **序列上限 6**:超出即置 overflow 态(HUD 显「未识别」、release 不派发)
  ——正常手势 1–3 段,>6 必是乱画,防病态轨迹无限增长。
- 增量式 API(`begin/addPoint/sequence`)供拖拽实时 HUD;等价纯函数
  `recognize(pts, minSegPx)` 供测试矩阵与录制画板(两者共享实现)。
  测试矩阵含 **45° 两侧反复跨界多段点列 → 单段**(一审中4 指定)。

### T2 动作域:内置动作目录(选) vs CommandRegistry 命令 id

映射要**持久化**,动作标识必须跨版本稳定。命令面板的条目是从菜单栏 QAction
运行时合成的(无稳定 id);CommandRegistry 里只有插件命令,内建「下一张/
放大」根本不在册。若为手势强行注册一批内建命令,改动面横跨菜单构建且与
palette 的合成路径打架——收益(任意命令可绑)首版用不上。
**内置动作目录**:`GestureActions` 常量表
`{id, 显示名, 图标id}`:`next/prev/zoom-in/zoom-out/rotate-cw/rotate-ccw/
close/refresh/fullscreen/delete`(10 个,覆盖默认 7 条 + 录制可选余量)。
派发在 MainWindow 侧 id→槽 映射。存储格式 `"SEQ=action"` 的 QStringList,
`action` 不含 `:`——未来 `command:<id>` 前缀可无冲突扩展。

### T3 右键菜单共存:三段全拥有 + viewportEvent 一次性吃 ContextMenu(一审高1/中3 定稿)

- **事件所有权**(一审中3,二审中4 补全):手势启用且 press 命中触发键 →
  ImageView 完整拥有 **press/move/release/doubleClick 四类**事件(全部
  accept+return,不调基类)——半吊子「press 过基类」会给 scene 发不配对的
  GraphicsSceneMouse 事件序列(qgraphicsview.cpp press/release 状态配对
  契约);**双击的第二次按下走 `mouseDoubleClickEvent`**,漏拦会破坏所有
  权契约,触发键 doubleClick 到达时按 press 同语义处理(起手势)。
  **「双击拖拽识别」只承诺中键触发**(三审中2):右键下第一次静态 release
  会同步 `menu.exec()` 占住输入,第二次按下多半到不了——这是正确行为
  (快速点右键=想要菜单),不做延迟菜单(交互灾难)也不硬保证右键双击拖;
  拦 doubleClick 的意义在所有权完整(到达即吃不漏基类),非交互承诺。
  E2E 双击拖拽用例以中键配置跑;右键侧断言静态点击弹菜单+doubleClick
  到达时不漏基类。
  **活动按钮身份**:press 记 `m_gestureButton`(initiating button),move
  只在其按住期间累计,release 只认它结束手势;**手势中其它按钮**的
  press/release 照常走基类(成对送 scene,不破坏不吞半截)。非触发键或
  禁用态 → 全程基类,行为与今日逐字节一致。ContextMenu 的平台合成**不
  依赖** mouse 事件是否被 accept(qwindow.cpp:2788),吃四类不影响静态菜单。
- move:累计位移 < 8px 静态阈值前不算手势开始(轨迹不画,防点击时闪线);
  达标后进入手势态,轨迹/HUD 全程更新。
- release:手势态 → 匹配派发/未识别淡出,置一次性
  `m_eatNextContextMenu`;非手势态(静态点击)→ 不置。
- **拦截点 = `ImageView::viewportEvent()` 最前**(一审高1):平台
  ContextMenu 事件 receiver 是滚动区 **viewport**(qwidgetwindow.cpp:1209
  `qt_last_mouse_receiver`),经 QAbstractScrollAreaFilter → `viewportEvent`
  → 基类内 `QFrame::event` → 策略 switch `CustomContextMenu` 时
  `emit customContextMenuRequested`(qwidget.cpp:9185-9186)——拦在
  `ImageView::event()` 根本不在链上,菜单照弹。viewportEvent 最前:旗标
  在场 **且 `reason()==QContextMenuEvent::Mouse`** → accept+清旗+return true
  (键盘菜单键 reason=Keyboard 不受旗标误吃);否则走基类,链路原样。
- 中键触发时无 ContextMenu 合成,旗标恒不置,天然简化。
- 备选「press 即消费 + 自己弹菜单」淘汰:把既有菜单逻辑搬进 ImageView,
  层次错位且 MainWindow 菜单构建(quickSaveMenu/wallpaperMenu 子菜单)拆
  不动。

### T4 反馈层 GestureOverlay:viewport 透明子件(选) vs QGraphicsScene 内画

轨迹/HUD/确认 pop 是**视口空间**瞬态元素,与场景(图像坐标系,受缩放/
旋转)无关——进 scene 要反变换,纯自找麻烦。透明子 widget 盖满 viewport
(`WA_TransparentForMouseEvents`,先例 QRubberBand 宿主模式),QPainter 画:
- 轨迹:点列折线,`QLinearGradient`(起点青 `--janus-cyan` → 头部品红
  `--janus-magenta`,userSpaceOnUse 语义按首尾点),宽 4px 圆头圆角,头部
  品红圆点 r=6;点数上限 4096(超出丢最老,视觉无感,防内存)。
- 实时 HUD(底部中):方向箭头串(↑↓←→,匹配=青/未识别=灰)+ 动作名。
  HUD 配色沿 FullScreenBar 的 kHud* 常量族(跨主题恒定深底)。
- 确认 pop(中心):动作图标(IconRepository)圆 + 动作名,1.1s 定时自隐。
- 结束淡出:release 后轨迹 300ms 渐隐(QTimer 驱动 opacity 重绘)。
- 纯呈现:`beginStroke/extendStroke(pt, seqText, actionName, matched)/
  finishMatched(icon, name)/finishFaded()/cancelStroke` 全 setter/信号无
  业务;resize 随 viewport(eventFilter 或宿主调 setGeometry)。

### T5 存储 GestureMap:QStringList "SEQ=action"(选) vs JSON 文档

映射条目就是「字符串→字符串」,QStringList 编码
(`{"R=next","DR=close",…}`)经 IConfigStore 原生往返,零解析依赖;JSON
杀鸡用牛刀。载入时逐条校验(序列字符 ∈ UDLR、长度 1–6、动作 ∈ 目录、
序列去重后到先得),坏条目静默丢弃(损坏配置不放大)。**空列表 ≠ 缺键**:
缺键 = 首次运行 → 写入默认 7 条;显式空列表 = 用户删光,尊重。
配置键:`ui/gestures/enabled`(默认 true)/`triggerButton`("right"|"middle",
默认 right)/`sensitivity`(0|1|2,默认 1)/`mappings`(QStringList)。
**校验补强**(一审低9):相邻字符不得相同(recognizer 折叠后不可能产出
`RR`,接受即死映射占位);`SEQ=action` 按**第一个** `=` 切分且两端非空。
**首次运行判定**(一审低9):QSettings 系后端对「空 QStringList」读回有
歧义(可能退化 invalid)——不以 mappings 键存在性判首次,另设
`ui/gestures/initialized`(bool):缺 → 首次(写默认 7 条 + 置 true);
在 → 尊重现列表(含用户删光的空表)。

### T6 派发安全:快照校验的排队执行 + QAction 门控(一审高2 强化) vs 裸 queued

裸 queued 只解决**调用栈生命周期**(release 栈先退完、receiver 亡后取消),
不保证**文档身份一致**:按住手势期间键盘/异步导航可把当前图从 A 换到 B,
排队的 `delete` 执行时读到的 `currentPath` 是 B——用户对着 A 画的手势删了
B(永久删除模式下即数据损失)。修:

- **入队时快照,执行时比对**:MainWindow 以 Direct 连接收
  `gestureTriggered(actionId)`,槽内抓 `m_shownPath` 快照(F18 强就绪信号,
  帧与路径同拍)后 `QTimer::singleShot(0, …)` 排队;执行 lambda 先比对
  `m_shownPath == 快照`,不一致 → 丢弃 + 日志(手势期间换图 = 用户意图已
  转移,任何动作都不该跨文档生效;导航/缩放类动作同样丢弃,语义统一)。
  空路径(无文档)时导航/打开类放行、文档类丢弃(动作表按需标注)。
- **破坏性动作门控**(二审中2 修正):`delete` 经既有成员
  `m_deleteAct->trigger()`(disabled 时 QAction 内部 no-op,加载期禁用态
  天然生效);`close` **没有**成员 QAction(现状是菜单 lambda 直调
  `document()->close()`)——不为手势新造菜单级 QAction(菜单语义不动),
  改走**守卫函数** `MainWindow::closeCurrentDocumentGuarded()`(doc 存在
  且 isOpen 才执行,否则 no-op);纯视图动作(zoom/rotate/fit)直调
  ImageView 方法(无禁用语义,无损失)。
- ImageView 侧仍先干净收尾(清手势态/轨迹淡出)再由排队动作执行。

### T7 设置页归属:独立「鼠标手势」页(选) vs 并入「常规」

映射列表 + 录制入口是重内容(设计稿独立面板),塞「常规」页会撑爆;独立页
插「托盘与后台」后。录制对话框(模态):画板(左键拖拽画,复用
`GestureRecognizer::recognize` 纯函数 + 简版轨迹绘制,**识别用当前设置页
灵敏度实时值**——一审中7:录制按 40 而运行按 64 会产出永远识别不出的
映射;三档一致性入测试)+ 实时「识别为」箭头 + 动作下拉(内置目录)+
已占用序列提示(选中序列已有映射 → 保存=覆盖,行内文案明示)+ 保存
(仅非空∧未 overflow∧规范化序列时可用)/取消。映射变更即写 config 并发 `gestureConfigChanged`
(F14 trayConfigChanged 同款),MainWindow 装配层重载 GestureMap。

## 3. 关键接口与类边界(均 ui/src 内部类)

```cpp
// GestureRecognizer.h — 纯逻辑,无 QWidget 依赖
class GestureRecognizer {
public:
    static constexpr int kMaxSequence = 6;
    static int minSegForSensitivity(int level);   // 0/1/2 → 64/40/26
    void begin(const QPoint& p, int minSegPx);
    void addPoint(const QPoint& p);               // 增量判向+折叠
    QString sequence() const;                     // "RU";overflow 时为空串
    bool overflowed() const;
    static QString recognize(const QVector<QPoint>& pts, int minSegPx);
    static bool isValidSequence(const QString& seq);   // ∈UDLR, 1..6
};

// GestureActions.h — 内置动作目录(常量表)
struct GestureActionInfo { QString id, title, iconId; };
namespace GestureActions {
    const QVector<GestureActionInfo>& all();
    const GestureActionInfo* find(const QString& id);   // 未知返 nullptr
}

// GestureMap.h — 持久映射(IConfigStore 注入,可测)
class GestureMap {
public:
    explicit GestureMap(janus::base::IConfigStore* config);
    void reload();                            // 载入+校验+坏条目丢弃
    QString actionFor(const QString& seq) const;   // 未映射返空
    QVector<QPair<QString, QString>> entries() const;   // 有序(呈现)
    void set(const QString& seq, const QString& actionId);   // 覆盖同序列
    void remove(const QString& seq);
    void resetToDefaults();                   // 默认 7 条(写盘)
    static QVector<QPair<QString, QString>> defaults();
};

// GestureOverlay.h — viewport 透明覆盖件,纯呈现(§2-T4)
class GestureOverlay final : public QWidget { …见 T4 API… };

// ImageView 增量(片5)
//   setGestureConfig(bool enabled, Qt::MouseButton trigger, int minSegPx);
//   setGestureMapLookup(std::function<QString(const QString&)>);  // seq→action
//   signals: gestureTriggered(const QString& actionId);
//   mousePress/Move/Release/**mouseDoubleClickEvent** 四类全拥有(§2-T3,
//   m_gestureButton 记 initiating button)+ viewportEvent 最前吃
//   ContextMenu(reason==Mouse ∧ 旗标)+ cancelGesture()(UngrabMouse/
//   WindowDeactivate/Hide/禁用/换图,§6-6:清态不派发不置旗)
//   Q_INVOKABLE simulateGestureForTest(const QVector<QPoint>&);   // 派发集成缝

// GestureOverlay 增量:setBottomInset(int px)(§6-5 真实几何让位)

// MainWindow 装配(片5;导出类加成员=ABI 变更,全量重编质量门,§6-8)
//   applyGestureConfig():读 config → view->setGestureConfig(...) + overlay
//     bottom inset(按当前可见 bar 实际 geometry,全屏进出/重排点重算)
//   手势派发(§2-T6):Direct 收 gestureTriggered → 抓 m_shownPath 快照 →
//     singleShot(0) 排队 → 执行前比对快照,不一致丢弃+日志;
//     delete=m_deleteAct->trigger()(门控);close=closeCurrentDocumentGuarded()
//     (doc open 才执行);refresh=refreshCurrentDocumentGuarded()
//     (invalidate+close+open,多页回第 1 页,archive no-op);纯视图直调
//   SettingsDialog::gestureConfigChanged → applyGestureConfig(转发范式同 F14)
```

## 4. 分片计划(每片可独立提交,TDD)

- **片1 GestureRecognizer + GestureActions**:纯核心 + 测试矩阵(直线四向/
  L 形/折返 UD/微抖不产向/斜 45° 主轴判定/短于阈值空序列/超长 overflow/
  三档灵敏度阈值/字符串互转校验)。
- **片2 GestureMap**:FakeConfig 注入——默认写入(缺键)vs 显式空列表、
  往返、set 覆盖同序列、remove、reset、坏条目丢弃(非法字符/超长/未知
  动作/重复序列到先得)。
- **片3 GestureOverlay**:offscreen——begin/extend 状态与 HUD 文案、
  matched/unmatched 配色态、确认 pop 定时自隐、轨迹点上限截断、
  cancel 清态、宿主 resize 跟随。
- **片4 设置「鼠标手势」页 + 录制对话框**:开关/触发键/灵敏度落键 +
  `gestureConfigChanged`、映射列表渲染与删除、录制画板(合成鼠标事件)
  实时识别、动作下拉、占用覆盖提示、保存写 config、恢复默认;页数断言
  随新页更新;「恢复默认」总按钮覆盖手势键(F14 片4 教训前置)。
- **片5 接通 + E2E**:ImageView 手势分支 + MainWindow 派发(快照校验/
  QAction 门控/bottom inset)。E2E(目标全部 viewport):合成右键拖拽 →
  gestureTriggered → 真切图;静态右键 → customContextMenuRequested 照发;
  手势后 ContextMenu 被吃且旗标一次性;Keyboard reason 不误吃;阈值内微动
  仍出菜单;中键触发配置;禁用态全直通(事件走基类);close 动作排队不崩
  (手势栈内关文档);**排队期间换图 → 动作丢弃不执行**(一审高2,delete
  用真临时文件断言不删);cancelGesture(WindowDeactivate 注入)清态不派发;
  **中键双击拖拽正常识别(右键双击不承诺,三审中2)+ 手势中左键点击成对
  走基类不破坏手势**(二审中4);refresh 重载真值(改写文件后像素变+多页
  回 page 0,二审中3)。

## 5. 测试计划(离线化缝)

- 识别:纯函数喂合成点列,全离线;增量与纯函数结果一致性(同点列双跑)。
- 存储:FakeConfig(内存版先例)。
- Overlay:offscreen 构造断文案/可见性/定时(setPopDurationForTest 缩时)。
- ImageView 手势(一审低8:目标必须是 **viewport**,否则测的是不在链上的
  假路径):`QTest::mousePress/mouseMove/mouseRelease` 以 `view.viewport()`
  为 target;ContextMenu 吃/放行以 `QContextMenuEvent(Mouse, …)`
  `sendEvent(view.viewport(), …)` 走真实 viewportEvent 链,断
  `customContextMenuRequested` spy 发/不发 + 旗标一次性;Keyboard reason
  不被误吃单列用例。
- `simulateGestureForTest`(Q_INVOKABLE)定位为**派发集成缝**(非 E2E 全
  真):快照校验/QAction 门控用它;真实事件链(合成 QMouseEvent 到
  viewport)单独用例保真;Windows 真机 shown-widget 原生右键顺序 smoke 入
  真机清单。
- GUI 系 test exe 三件套照旧(offscreen/QT_PLUGIN_PATH/-o 报告)。

## 6. 风险与安全

1. **右键菜单回归**(最高风):静态阈值 8px 内点击必须走原菜单——E2E 双向
   断言(静态出菜单/手势吃菜单/吃旗一次性);禁用手势时全事件直通基类,
   行为与今日完全一致(默认开,但识别只在拖拽达标后才有副作用)。
2. **手势栈内销毁**(§2-T6):派发统一 queued;ImageView 收尾先于动作执行;
   E2E 用 close 动作压真。
3. **病态输入**:序列上限 6 + 轨迹点上限 4096 + 阈值下限 26px(灵敏度枚举,
   不接受任意数)——无无界增长面。
4. **配置损坏**:GestureMap 载入全量校验丢弃坏条目;枚举键(trigger/
   sensitivity)越界钳默认;不放大不崩溃。
5. **与全屏/对比/裁剪模式共存**:裁剪与对比只占左键,手势右/中键正交;
   全屏下画布仍是 ImageView,手势照常。**HUD 底部让位用真实几何**(一审
   中6):FullScreenBar/PlaybackBar/CompareBar 尺寸全部按字体动态派生且
   parent=viewport(同父竞 z)——固定上移量必失准。GestureOverlay 提供
   `setBottomInset(px)`,MainWindow 在全屏进出/工具条重排点按**当前可见
   bar 的实际 geometry** 计算 inset 喂入;z 契约:各 bar 恒在 overlay 之上
   (bar 侧既有 raise 时机保持,overlay 创建即 lower 至 bar 下)。
6. **手势中途丢失捕获**(一审中5):Alt+Tab/窗口隐藏/UngrabMouse/手势中
   文档切换 → 不保证收到 release,状态可能永久残留。统一
   `cancelGesture()`:清 recognizer/轨迹/HUD/active 态,**不派发动作、不置
   吃菜单旗标**;挂接点 = `QEvent::UngrabMouse`/`WindowDeactivate`/`Hide`
   (viewportEvent/event 拦)+ 禁用手势配置变更 + 文档换图(shownPath 变)。
7. **触摸/笔:首版明确不支持**(一审低10):QGraphicsView 对 Touch/Tablet
   有独立分发路径,并非保证合成等价右/中键 QMouseEvent——不以「一台设备
   验一次」声称等价。F35 是鼠标功能;笔侧键支持留后续按设备验证。
8. **ABI**(二审高1 修正):`ImageView.h` 在 ui/src 非导出——但派发装配落
   `MainWindow`(**JANUS_UI_API 导出类**),新增成员(GestureMap 指针/守卫
   函数)= 对象布局变化 = **ABI 变更成立**。处置沿 F14 同型惯例:不做
   sidecar 规避(收益低、割裂装配语义),承认变更并以**全量构建(依赖
   exe 全重编)+ 全量 ctest** 质量门收口(记忆 stale-exe-abi-after-header-
   change 口径)。

## 7. 与既有子系统交互面(审查清单)

- 右键菜单链(MainWindow customContextMenuRequested):零改动,共存靠
  ImageView 事件层(§2-T3)。
- CommandRegistry:本轮不触(§2-T2 淘汰理由成文,后续扩展预留前缀)。
- SettingsDialog:新页遵循 addPage 惯例;搜索过滤自动覆盖;恢复默认总按钮
  必须覆盖手势键(F14 片4 同类缺陷前置规避)。
- IconRepository:动作图标复用既有 id(next/prev/zoom-in/zoom-out/
  rotate-cw/rotate-ccw/close/fullscreen/trash);「刷新」缺——补一枚
  设计稿 i-refresh(F14 补 clipboard/power 先例)。
- ThemeService:overlay HUD 用 kHud* 恒定深底(跨主题);轨迹青/品红为
  品牌色常量。
