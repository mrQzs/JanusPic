# T9:目录扫描后台化 + 排序键预取

> 规划来源:`docs/design/R1-perf-roadmap-implementation-plan.md` §9(T9 占位)与
> `docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`(P2 第 5 条
> 「超万张/网络盘场景」)。
> 流程:本文过 Codex 设计门(2gate 阶段 B)后分片 TDD 实施,每片过实现门。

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
- G2 **扫描后台化**:setCurrent/refresh 的文件系统遍历移出 GUI 线程——
  seed 文件即时可看(单条视图立即可用),全量列表后台补齐后经事件刷新
  UI;开图路径不再被目录规模拖住。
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

### 2.2 T9.2 扫描后台化

**方案(推荐)**:DirectoryNavigator 改继承 QObject(实现类变化,
`IDirectoryNavigator` 纯接口不动,ABI 无涉);扫描任务进全局
`QThreadPool`(与解码池隔离?——用独立单线程池,防扫描任务被解码
任务排队饿死,也防扫描占用解码槽)。

- **setCurrent(seed) 新时序**:
  1. 同步:seed 是文件 → `m_entries={seed}, m_allEntries={seedEntry},
     m_index=0` 立即可看可导航(单条视图);seed 是目录 → 空视图。
     返回值语义改「受理且 seed 可用」。
  2. 自增扫描代际 `m_scanGeneration`,worker 执行
     `entryInfoList`+Entry 填充(**worker 只碰局部数据**,不读成员)。
  3. 回投 GUI(QMetaObject::invokeMethod queued):代际不符丢弃;
     符合则落 `m_allEntries` → applyView(保持当前路径定位,
     locatePreferred 既有逻辑)→ 发完成事件。
- **refresh() 同构**:同步保留现视图(不清空——刷新期间旧列表照常
  可导航,这本身就是体验改进),后台重扫回投替换。返回值语义改
  「受理」(原「当前路径仍在」的判定移到回投后事件消费方——
  MainWindow watcher 流程的续看逻辑改在事件处理器里做,见 §3)。
- **完成事件**:navigator 构造注入 `IEventBus*`(CoreContext 建它时
  已有 bus),回投后 publish 既有 **`kDirectoryChanged`**(语义
  「目录视图已更新」,消费方现有刷新逻辑复用——需审计订阅方对高频
  发布的幂等性)+ payload 加 `{"origin":"scan"}` 供区分。
  备选:新 topic——消费方须逐个新增订阅才能感知后台补齐,漏订即
  列表陈旧;复用使既有刷新语义自动正确。淘汰新 topic。
- **竞态矩阵**(§5 全覆盖):
  - 连开 A/B 目录:B 自增代际,A 的回投丢弃;
  - 扫描中 refresh / watcher 触发:代际去重(在飞同目录扫描存在则
    仅标记 dirty,回投后自动补一轮);
  - 扫描中 setSortMode/setNameFilter:作用于当前已知视图(纯内存,
    立即生效),回投后 applyView 自然沿用新模式;
  - 析构:代际置哨兵 + `waitForDone`(独立池,不拖解码池)。
- **UI 语义变化(明示)**:扫描完成前 count()/entries() 只含 seed——
  状态栏「x/y」短暂显示 1/1,完成事件后跳全量;next/previous 在此
  窗口内回绕自身(无操作感)。窗口 = 后台扫描耗时(本地 SSD 万张
  ~百 ms)。记录为可接受权衡;若需要,`isScanning()` 探针供 UI 显示
  忙态(实施时按需)。

### 2.3 排序键与后台化的交互

Entry 在 worker 填充(stat 全在后台),GUI 侧 applyView 纯内存——
两片叠加后,**GUI 线程从此零文件系统遍历/零排序 stat**。

## 3. 关键接口/类边界

- `core/src/DirectoryNavigator.{h,cpp}`:Entry 结构、QObject 化、
  扫描池与代际、回投;`IDirectoryNavigator` 纯接口零变化(消费方
  零改动编译)。
- `core/src/CoreContext.cpp`:构造注入 bus(一行)。
- `ui/src/MainWindow.cpp`:watcher refresh 流程的「刷新后续看/最近邻」
  判定从 refresh() 返回值迁到 kDirectoryChanged 处理器(该处理器
  已存在,幂等性审计后小改);其余 12 处消费零改动。
- 事件:复用 `kDirectoryChanged` + origin 字段。

## 4. 分片计划

| 片 | 内容 | 独立验证 |
|---|---|---|
| T9.1 排序键预取 | §2.1 Entry 结构+纯内存排序 | tDirectoryNavigator 既有用例全绿(行为等价)+新用例(排序正确性含同 mtime 并列名序、过滤零 QFileInfo);全量 ctest |
| T9.2 扫描后台化 | §2.2 QObject 化+代际+回投+事件 | 竞态矩阵用例(§5)+ MainWindow watcher 流程回归 + E2E;全量 ctest |

## 5. 测试计划

- **T9.1**:①mtime/size/name 三模式排序结果与改造前 golden 一致
  (含同键并列按名序);②过滤+排序组合;③refresh 后键更新(改写
  文件 mtime → 重扫后排序位置变化);④降序;⑤空目录/单文件。
- **T9.2(tDirectoryNavigator 扩展,QSignalSpy/EventBus 收集)**:
  ①setCurrent(文件) 同步 seed 可看(count==1/currentPath==seed),
  完成事件后全量(count==N/定位保持);②连开 A→B:A 回投丢弃,
  终态 B(压测 ×10);③扫描中 refresh:dirty 补轮,终态最新;
  ④扫描中 setSortMode:完成后新模式生效;⑤析构在飞不崩(ASAN 级
  验证靠 ctest 全量);⑥MainWindow watcher:改目录内容 → refresh
  受理 → 事件后续看/最近邻语义保持(既有 E2E 回归)。
- 万张性能:手工基准记录(docs/perf,不入门禁)——本地万张目录
  setCurrent 的 GUI 阻塞时长前后对照。
- 全量门:每片 `cmake --build`(Release)+ `ctest -C Release`,
  Debug 抽验。

## 6. 风险与安全

| 风险 | 级 | 缓解 |
|---|---|---|
| refresh() 返回值语义变化破坏调用方 | 中 | 全部调用点审计(22 处);MainWindow watcher 判定迁事件处理器,专项回归 |
| kDirectoryChanged 高频/重复发布触发消费方重活 | 中 | 订阅方审计(实施时逐个核);扫描代际去重天然限频 |
| 扫描窗口内 UI 短暂 1/1 计数 | 低 | 明示权衡;isScanning 探针备用 |
| worker 与 GUI 数据竞争 | 中 | worker 只碰局部,结果值传递回投;成员仅 GUI 线程触碰(与 DocumentSession in-flight 同规) |
| 析构时在飞任务 | 中 | 独立池 waitForDone + 代际哨兵;用例⑤ |
| entryInfoList 在网络盘极慢导致完成事件迟到 | 低 | 后台不卡 UI;seed 单条视图先行;超时不设(与现状一致,只是不卡) |

安全面:无新增外部输入解析;路径全程 QDir/QFileInfo 标准通道。
