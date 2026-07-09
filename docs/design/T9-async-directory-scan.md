# T9:目录扫描后台化 + 排序键预取

> 规划来源:`docs/design/R1-perf-roadmap-implementation-plan.md` §9(T9 占位)与
> `docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`(P2 第 5 条
> 「超万张/网络盘场景」)。
> 流程:本文过 Codex 设计门(2gate 阶段 B)后分片 TDD 实施,每片过实现门。
> **修订记录**:v2(2026-07-10)——设计门一审 5 条(2高3中)全采纳,
> T9.2 **范围收窄+契约重定**:
> ①(高)refresh() 受理制破坏删除/移动后同步取最近邻续看
> (`MainWindow.cpp:2790/3134` 的 refresh→currentPath→openPath 链)→
> **refresh() 维持同步语义不动**,T9.2 仅后台化 setCurrent(首开万张
> 才是核心痛点;refresh 是刚扫过目录的重扫,OS dentry 缓存热,卡顿
> 数量级小)——高1 连锁整体消解,watcher 判定也不迁;refresh 后台化
> 独立评估记非目标;
> ②(高)seed 单条视图污染快照型入口(放映/对比/双页/打印/插件
> entries() 在扫描窗口拿 {seed} 建长期任务不自动扩展)→ 接口尾插
> `bool isScanning() const`;MainWindow 四个多图入口在扫描中**排队到
> 完成事件执行**(pending 动作,极短窗口);邻居预读移到完成事件;
> 插件侧窗口(用户手动触发对话框,概率极低)记已知限制(§2.2);
> ③(中)kDirectoryChanged 复用假设不成立(MainWindow 是其发布方
> 而非订阅方,语义「变化且已 refresh」与「初次扫描完成」混杂)→
> **新 topic `directory.scanCompleted`**(payload dirPath/generation/
> currentStillExists),MainWindow 显式订阅做完成刷新+pending 执行+
> 邻居预读;
> ④(中)setCurrent 异常路径契约钉死:同步 seed 视图仅当
> `exists && isFile && 扩展受支持`;missing/unsupported seed → 空视图
> +受理扫描,完成事件后回退首图(旧语义异步达成);返回值语义改
> 「seed 立即可用或目录已受理」,`openPath` 的失败清缩略图判定适配
> (§2.2/§3);
> ⑤(中)竞态测试加确定性注入点:实现类
> `setScanExecutorForTest`(可阻塞/放行/插队,不进公共接口),
> 代际/dirty 矩阵不靠 sleep 赌时序(§5)。
> **v3(2026-07-10)**——二审 3 条(1高1中1低)全采纳:
> ①(高)**目录 seed 契约补齐**——「打开文件夹/拖放目录」入口
> (`MainWindow.cpp:2031/3803`)是 setCurrent(dir)+立刻 openCurrent(),
> 异步后同步阶段无 currentPath,openCurrent no-op 且完成事件未规划
> 首图打开 → scanCompleted 处理器新增职责④:**目录 seed 的扫描完成后
> openCurrent 打开首图(空目录则走既有空态 UI)**,payload 加
> `seedWasDirectory`;专项用例(§5 ⑧);②(中)扫描中 refresh()
> 作废在飞扫描后 scanCompleted 不发,pending 多图动作/邻居预读补做
> **断链** → refresh 作废在飞扫描时**同步发布同一 scanCompleted**
> (refresh 已同步达成同等真值,事件排水 pending;§2.2 竞态矩阵改);
> ③(低)清除收窄前残留措辞(§1 G2「setCurrent/refresh 移出」→
> 仅 setCurrent;§2.3「GUI 从此零遍历」→「首开路径零遍历,refresh
> 遍历保留但排序 stat 归零」)。**三审过门待确认。**

## 1. 背景与目标

**现状(2026-07-10,`core/src/DirectoryNavigator.cpp` 全 210 行实测)**:

- **全同步**:`setCurrent/refresh` 在调用线程(GUI)执行
  `QDir::entryInfoList`(rescan)+ 过滤 + 排序(applyView)。万张目录/
  网络盘 = 开图路径上的秒级卡顿。
- **排序键重复 stat(最大热点)**:`comparePath` 每次比较都新构造
  `QFileInfo(a)/QFileInfo(b)` 再取 `lastModified()/size()`——mtime/size
  排序是 **O(n·log n) 次文件系统 stat**(QFileInfo 无跨实例缓存);
  name 排序同样每比较 2 次 QFileInfo 构造取 fileName。rescan 时
  entryInfoList 拿到的 QFileInfoList(stat 已填充)被丢弃只留 path,
  排序时全部重新 stat——万张 mtime 排序在网络盘上是灾难级。
- 消费面:22 处/9 文件(MainWindow 13 处为主,含开图 setCurrent、翻页
  next/previous、opened 后邻居预读 entries()、watcher 触发 refresh;
  sorting/collage/batch 等插件读 entries),全部同步语义。
- `DirectoryNavigator` 非 QObject,构造仅持 registry;`kDirectoryChanged`
  topic 既有语义「目录内容变化且 UI 已 refresh」。

**目标**:

- G1 **排序键预取**:rescan 一次遍历把 (path, fileName, mtimeMs, size)
  收进条目结构(entryInfoList 的 stat 结果不再丢弃),applyView 排序
  纯内存比较——万张 mtime/size 排序**零额外 stat**,name 排序零 QFileInfo
  重复构造。同步语义与接口零变化,独立落袋。
- G2 **扫描后台化(仅 setCurrent,v2 收窄)**:首开目录的文件系统遍历
  移出 GUI 线程——seed 文件即时可看(单条视图立即可用),全量列表后台
  补齐后经事件刷新 UI;开图路径不再被目录规模拖住。refresh() 维持同步
  (删除/移动/watcher 链零改动),其遍历保留但排序 stat 经 G1 归零。
- G3 竞态与生命周期全程可证:扫描代际(连开目录/refresh 竞态)、析构
  waitForDone、watcher 重入,专项用例锁死。

**非目标**(防蔓延):

- 不做增量/分批交付(QDirIterator 每 N 条回投渐进可导航):后台化后
  扫描不卡 UI,万张 entryInfoList 后台耗时百 ms~秒级,一次回投的窗口
  可接受;分批引入「部分列表上的排序稳定性/定位漂移」复杂度,等真实
  超大目录反馈再立项。
- 不做隐藏文件/子目录递归(D7 既有决策,接口不动)。
- 不做排序键的持久缓存(跨会话):会话内预取已覆盖热点;持久化引入
  失效一致性问题。
- 不改 `IDirectoryNavigator` 既有同步查询接口语义(entries/count/next
  等仍即时返回「当下已知视图」)。

## 2. 方案与取舍

### 2.1 T9.1 排序键预取(纯同步改造,先行落袋)

```cpp
struct Entry {           // 内部结构(不进接口)
    QString path;
    QString fileName;    // 排序/过滤共用(现 applyView 过滤也每条构造 QFileInfo)
    qint64  mtimeMs = -1;
    qint64  size    = -1;
};
QVector<Entry> m_allEntries;   // 原 QStringList
```

- rescan:`entryInfoList(filters, Files, NoSort)` 的 QFileInfo 逐个取
  fileName/lastModified/size 填 Entry(该 QFileInfo 由 entryInfoList
  产出,stat 已填充,取值零额外 I/O)。
- applyView:过滤用 `e.fileName`(省每条 QFileInfo 构造);排序比较器
  改纯内存字段比较(QCollator 仍用于 fileName);`m_entries` 维持
  QStringList(对外投影,接口零变化)。
- 收益:万张 mtime 排序 ~2×10⁵ 次 stat → 0;切排序模式(setSortMode
  →applyView)从重新全量 stat 变纯内存重排(网络盘从分钟级到毫秒级)。
- 备选:QFileInfo 直接存列表(不拆字段)——QFileInfo 的 stat 缓存跨
  refresh 不失效(拿旧值),且 d-ptr 较重;显式字段结构一次取值语义
  清晰。淘汰。

### 2.2 T9.2 setCurrent 扫描后台化(v2 收窄:refresh 维持同步)

**范围定案(一审高1)**:仅后台化 **setCurrent**(首开陌生目录是
万张/网络盘的核心痛点);**refresh() 同步语义原样保留**——删除/移动
后「refresh→currentPath→openPath 最近邻」同步链(`MainWindow.cpp:
2790/3134`)与 watcher 流程零改动,且 refresh 面向刚扫过的目录
(OS dentry 缓存热),卡顿数量级本就小。refresh 后台化独立评估,
记非目标。

**方案**:DirectoryNavigator 改继承 QObject(实现类变化,
`IDirectoryNavigator` 纯接口除 `isScanning()` 尾插与 setCurrent 契约
注释修订外不动);扫描任务进**独立单线程池**(防被解码任务饿死/
防占解码槽)。

- **接口尾插×1 + 语义修订×1**(消费方零重编不成立——改导出头,
  全量重建,ABI 记忆条目适用):
  - `virtual bool isScanning() const`(尾插):后台扫描在飞。
  - `setCurrent` 返回值语义改「seed 立即可用 **或** 目录扫描已受理」;
    同步 seed 视图仅当 `exists() && isFile() && 扩展受支持`(一审
    中4:missing/unsupported seed 不入 entries(),空视图受理扫描,
    完成事件后 locatePreferred 回退首图——旧语义异步达成)。
- **setCurrent(seed) 时序**:
  1. 同步:合法 seed → `m_entries={seed}`、`m_index=0` 单条视图
     立即可看;否则空视图。
  2. 自增扫描代际,worker 执行 `entryInfoList`+Entry 填充
     (**worker 只碰局部数据**,结果值传递)。
  3. 回投 GUI(queued):代际不符丢弃;符合则落 `m_allEntries`
     → applyView(locatePreferred 保持当前定位/回退首图)→ 发
     完成事件。
- **完成事件(一审中3:弃复用改新 topic)**:navigator 构造注入
  `IEventBus*`(CoreContext 已有 bus),publish
  **`directory.scanCompleted`**(payload:dirPath/generation/
  currentStillExists/**seedWasDirectory**)。MainWindow 显式订阅:
  ①syncThumbnails/updateStatus 全量刷新;②执行 pending 多图动作
  (下条);③邻居预读(opened 时若 isScanning 则跳过,完成事件
  补做——一审高2 的「首轮错过」);④**目录 seed 完成后
  openCurrent() 打开首图**(二审高1:「打开文件夹/拖放目录」入口
  是 setCurrent(dir)+立刻 openCurrent,异步后同步阶段无 currentPath
  → 首图打开移到完成事件;空目录走既有空态 UI)。既有
  `kDirectoryChanged`(watcher 发布,语义「变化且已 refresh」)
  不动,两事件语义分离。
- **扫描窗口的多图入口(一审高2)**:放映/对比选片/双页/打印四个
  MainWindow 入口在 `isScanning()` 时**记入 pending 队列,完成事件
  统一执行**(窗口=本地万张 ~百 ms,用户感知为「略迟弹出」);
  插件面(batch/collage/convert/image-to-pdf 读 entries())为用户
  手动触发对话框,命中窗口概率极低,拿到部分列表可经对话框内刷新
  复原——记已知限制,不加插件侧接线(改动面/收益比失衡)。
- **竞态矩阵**(§5 全覆盖,确定性注入见一审中5):
  - 连开 A/B 目录:B 自增代际,A 回投丢弃;
  - 扫描中 refresh():同步重扫**并使在飞扫描代际作废**(refresh
    结果就是最新真值,回投到达时丢弃——同步优先);**作废的同时
    同步发布同一 scanCompleted**(二审中1:否则 pending 多图动作/
    邻居预读等着永不到来的完成事件断链——refresh 已达成同等真值,
    事件负责排水);
  - 扫描中 setSortMode/setNameFilter:作用于当前已知视图(纯内存
    立即生效),回投后 applyView 沿用新模式;
  - 析构:代际哨兵 + 独立池 `waitForDone`。
- **UI 语义(明示)**:扫描窗口内 count()/entries() 只含合法 seed
  (状态栏短暂 1/1);next/previous 单条回绕自身,不排队不重开
  (显式 no-op 感,窗口极短)。

### 2.3 排序键与后台化的交互

Entry 在 worker 填充(setCurrent 路径 stat 全在后台),GUI 侧 applyView
纯内存——两片叠加后,**首开路径 GUI 零文件系统遍历**;refresh 仍在
GUI 同步遍历(v2 收窄),但其排序 stat 经 T9.1 归零(热缓存目录的
遍历本身毫秒级)。

## 3. 关键接口/类边界

- `core/include/janus/core/IDirectoryNavigator.h`:尾插
  `isScanning()`,setCurrent 契约注释改写(**改导出头 ⇒ 全量重建**,
  stale-exe 记忆条目适用)。
- `core/src/DirectoryNavigator.{h,cpp}`:Entry 结构、QObject 化、
  独立扫描池与代际、回投、`setScanExecutorForTest` 注入点。
- `core/src/CoreContext.cpp`:构造注入 bus(一行)。
- `core/include/janus/core/IDocumentSession.h`(topics 区):新增
  `kDirectoryScanCompleted`。
- `ui/src/MainWindow.cpp`:订阅 scanCompleted(全量刷新+pending
  多图动作+邻居预读补做);四个多图入口加 isScanning 排队;
  openPath 失败判定适配新返回值语义;**refresh 相关 13 处消费零
  改动**(同步语义保留)。
- 事件:新 topic,`kDirectoryChanged` 语义不动。

## 4. 分片计划

| 片 | 内容 | 独立验证 |
|---|---|---|
| T9.1 排序键预取 | §2.1 Entry 结构+纯内存排序 | tDirectoryNavigator 既有用例全绿(行为等价)+新用例(排序正确性含同 mtime 并列名序、过滤零 QFileInfo);全量 ctest |
| T9.2 扫描后台化 | §2.2 QObject 化+代际+回投+事件 | 竞态矩阵用例(§5)+ MainWindow watcher 流程回归 + E2E;全量 ctest |

## 5. 测试计划

- **T9.1**:①mtime/size/name 三模式排序结果与改造前 golden 一致
  (含同键并列按名序);②过滤+排序组合;③refresh 后键更新(改写
  文件 mtime → 重扫后排序位置变化);④降序;⑤空目录/单文件。
- **T9.2(tDirectoryNavigator 扩展;确定性靠 `setScanExecutorForTest`
  注入——可阻塞/放行/按序释放回投,不赌 sleep 时序,一审中5)**:
  ①setCurrent(合法文件) 同步 seed 可看(count==1/isScanning true),
  放行后完成事件(count==N/定位保持/isScanning false);
  ②setCurrent(missing/unsupported seed):同步空视图不入 entries,
  完成后回退首图(旧契约异步达成);③连开 A→B:阻塞 A、放行 B、
  再放 A——A 回投丢弃终态 B(注入点确定序);④扫描中同步 refresh():
  立即最新真值且在飞回投作废;⑤扫描中 setSortMode:完成后新模式;
  ⑥析构在飞不崩;⑦MainWindow:扫描中触发放映→pending→完成事件后
  启动且拿全量列表;opened 时 isScanning 跳过邻居预读、完成事件补做
  (计数断言);删除/移动最近邻既有 E2E 全绿(refresh 同步未动);
  ⑧**目录 seed**(二审高1):setCurrent(目录)→完成事件后首图已开
  (打开文件夹/拖放目录两入口 E2E);空目录→空态 UI;
  ⑨**扫描中 refresh 排水**(二审中1):阻塞扫描→排 pending 放映→
  同步 refresh()→scanCompleted 已同步发布、pending 已执行、在飞回投
  丢弃(注入点确定序)。
- 万张性能:手工基准记录(docs/perf,不入门禁)——本地万张目录
  setCurrent 的 GUI 阻塞时长前后对照。
- 全量门:每片 `cmake --build`(Release)+ `ctest -C Release`,
  Debug 抽验。

## 6. 风险与安全

| 风险 | 级 | 缓解 |
|---|---|---|
| setCurrent 返回值/seed 契约变化破坏调用方 | 中 | 契约收紧(合法 seed 才入视图);openPath 失败判定适配;missing-seed 用例②锁旧语义异步达成 |
| 扫描窗口多图入口拿部分列表 | 高→已机制化 | MainWindow 四入口 pending 队列化+完成事件执行(一审高2);插件面记已知限制 |
| scanCompleted 与 kDirectoryChanged 语义混用 | 中→已机制化 | 新 topic 分离(一审中3);watcher 链路零改动 |
| 扫描窗口内 UI 短暂 1/1 计数 | 低 | 明示权衡;isScanning 探针已入接口 |
| worker 与 GUI 数据竞争 | 中 | worker 只碰局部,结果值传递回投;成员仅 GUI 线程触碰(与 DocumentSession in-flight 同规) |
| 析构时在飞任务 | 中 | 独立池 waitForDone + 代际哨兵;用例⑥ |
| 改导出头后陈旧 exe 伪 flaky | 中 | 全量重建后跑测(stale-exe 记忆条目) |
| entryInfoList 在网络盘极慢导致完成事件迟到 | 低 | 后台不卡 UI;seed 单条视图先行;超时不设(与现状一致,只是不卡) |

安全面:无新增外部输入解析;路径全程 QDir/QFileInfo 标准通道。
