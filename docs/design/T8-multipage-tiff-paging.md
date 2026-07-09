# T8:多页 TIFF 翻页 UI

> 规划来源:`docs/design/R1-perf-roadmap-implementation-plan.md` §9(T8 占位)与
> `docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`(「正确性缺口:
> 多页 TIFF 能力在 core 已有但 UI 不可达」;P2 第 4 条「纯接线」)。
> 流程:本文过 Codex 设计门(2gate 阶段 B)后分片 TDD 实施,每片过实现门。
> **修订记录**:v2(2026-07-10)——设计门一审 3 条(2高1中)全采纳:
> ①(高)同 path 异页的陈旧回投覆盖终态——现 onFrameReady 只校验文件
> 代际与 `path == m_currentPath`(`DocumentSession.cpp:168/200`),同文件
> 异页 path 相同,晚到的旧页结果会通过并发布 opened → 回投显式携带
> frameKey+navGen,翻页自增导航代际,不匹配「只入缓存不发布」(§2.1,
> §5 必跑用例:连发 setCurrentPage(1)/(0) 终态一致);②(高)cache-hit
> 路径丢 pageCount——prefetch→open / close→reopen 同步命中不经 worker
> (`DocumentSession.cpp:226`),m_pageCount 停默认 1,翻页 UI 不可达 →
> FrameEntry 追加 pageCount 字段随缓存恢复(§2.2,§5 用例:prefetch→open
> 后 pageCount==2 且零解码);③(中)setCurrentPage 受理即返的 pending
> 契约钉死:cache miss 翻页发 kDocumentLoading(payload 追加 page)复用
> 既有动作禁用链,**currentPage 成功才提交**(pending 期状态栏/currentImage
> 同步为旧页,opened 原子切新页;页失败发 error 停留旧页)(§2.1)。
> **v3(2026-07-10)**——二审 3 条(2高1中)全采纳:①(高)「页失败
> 停留旧页」未闭合到 UI——既有 loading 流程 150ms 后清旧画面、
> kDocumentError 处理无条件 clearImage+清缩略图+禁用动作
> (`MainWindow.cpp:3389/3456`),页级失败会话停旧页但 UI 变错误态不恢复
> → loading/error 处理器加 **page-aware 分支**:payload 带 page 的翻页
> loading 不清画面不走 150ms 清屏、仅禁危险动作;带 page 的页级 error
> 仅状态栏提示、保持旧页画面与动作态(§2.4,§5 T8.2 页失败 UI 用例);
> ②(高)**path-only 编辑对话框守卫漏审**——color-adjust/filters/frame/
> resize/watermark 五插件对话框应用前仅比对 currentPath() 防陈旧,翻页
> 同 path 可穿透,旧页对话框结果会应用到新页 → 守卫升级 (path, page)
> 元组(currentPage() 已在尾插 ABI 面,五处同构小改)+ 回归用例
> (§2.5 新增,T8.2 承接);③(中)pending 期 no-op 规则钉死:存在
> pending 时任何 setCurrentPage(**含目标==已提交页**)都作为新导航处理
> (自增 navGen 软取消旧 pending),仅「无 pending 且目标==当前页」才
> no-op——防实现写 `if (page==m_currentPage) return` 使连发回退失效
> (§2.1)。
> **v4(2026-07-10)**——三审 1 条中级采纳:(path,currentPage()) 守卫
> 覆盖不到 **pending 窗口**(loading 发出后 opened/error 前,
> currentPage() 按契约仍报旧页,旧页对话框 accept 双比对相等穿透;
> `applyImage` 防御闸 `MainWindow.cpp:270` 也只按 path 拦,同文件异页
> 挡不住)→ **applyImage 单点闸 page-aware 化**:m_shownPath 旁增
> m_shownPage,带 page 的 loading 置 m_pagePending(opened/error 清),
> 闸条件加 (path,page) 双比对 + m_pagePending 拒——两层互补:插件守卫
> 挡「翻页完成后」陈旧,单点闸挡「pending 窗口」竞态(§2.5);§5 补
> 用例「页0 开对话框→cache-miss 翻页→opened 前 accept→拒」。三审确认
> 其余三条修订闭合。**四审过门。**

## 1. 背景与目标

**现状(2026-07-10,代码实测)**:

- 解码侧缝已留:`IImageStream::frameCount()` 各源如实上报
  (TiffImageStream 构造带真实页数、WicImageStream 上报 GetFrameCount;
  Qt/RAW/SVG/HEIF 恒 1);`readFrame(int index)`/`readFrameScaled(int, QSize)`
  支持任意页(TIFF 走 `TIFFSetDirectory`,`TiffImageSource.cpp:403`;WIC 走
  `GetFrame(index)`)。多页测试样张构造先例已有
  (`TiffImageSourceTest.cpp:254` frameCount==2)。
- 会话层无页概念:`DocumentSession::decode` 写死
  `readFrame(0)`/`readFrameScaled(0, …)`(`DocumentSession.cpp:66-68`);
  `FrameCache` key = 裸路径 QString;in-flight/代际/负缓存 key 同为裸路径;
  `IDocumentSession` 无页 API。
- UI 无页指示、无翻页命令;GIF/APNG 动画走 ImageView 的 **QMovie 独立通道**
  (`ImageView.cpp:204 setMovie`),与多页静态帧语义天然分流(QtImageSource
  frameCount 恒 1,动画不触发翻页 UI;TIFF 被专用源 priority 20 抢先)。
- `kDocumentOpened` 消费方审计:MainWindow(视图状态施加/EXIF 刷新/undo
  基态重建)+ 4 编辑插件(annotation/redeye/geometry/mosaic 的中间态
  clear/reset)。

**目标**:

- G1 页语义进会话:`IDocumentSession` 尾插页 API(pageCount/currentPage/
  setCurrentPage),解码按页参数化,FrameCache key 带页号(翻回已看过的页
  零解码)。
- G2 翻页 UI 可达:菜单「查看 ▸ 上一页/下一页」+ `Ctrl+PgUp`/`Ctrl+PgDn`
  (主流看图器惯例:IrfanView/XnView 同键)+ 状态栏「页 x/N」指示;
  单页文档命令禁用、指示隐藏。
- G3 翻页语义 = 「同文件的轻量级切图」:复用 `kDocumentOpened` 事件
  (payload 追加 page/pageCount 字段)——编辑插件中间态随之清理(不同页
  = 不同像素基座,老标注/红眼框失义,**正确**)、undo 基态重建、per-image
  视图状态按 path 沿用(翻页不跳缩放,符合直觉)。

**非目标**(防蔓延):

- 不做页缩略图条/页跳转对话框(浮出式页面板是 XL 级 UI;状态栏指示 +
  顺序翻页覆盖主场景——多页 TIFF 主用户是扫描件/传真/科研栈,顺序读)。
- 不做相邻页 prefetch(`prefetch(paths)` 的页语义化涉 ABI 面扩张;同文件
  顺序读页 I/O 热,收益待实测,记将来项)。
- 不做动画格式(GIF/APNG/animated WebP)的帧步进 UI:动画归 QMovie 通道,
  多页命令对其禁用(frameCount==1 如实上报)。
- 不做每页独立视图状态/独立编辑栈:页共享同一 path 的视图记忆与编辑语义
  (翻页丢弃未保存编辑,与切图同语义,由既有切图确认路径把关)。
- 不动 `prefetch`/`invalidate` 的对外 ABI 签名(多页失效在实现内清全页)。

## 2. 方案与取舍

### 2.1 会话页 API(ABI 尾插)

```cpp
// IDocumentSession 尾部追加(host 新+插件旧安全;插件新+host 旧由
// manifest ABI 版本把关——与 R1/T2.3 尾插同规):
virtual int  pageCount() const = 0;          // 未开/单页 = 1
virtual int  currentPage() const = 0;        // 0-based;未开 = 0
virtual void setCurrentPage(int page) = 0;   // 钳 [0, pageCount);受理即返
```

- `open()` 重置页 0;`setCurrentPage` 走既有异步解码管线(Current 类任务、
  导航代际软取消、降采样 hint 全沿用),完成发 `kDocumentOpened`
  (payload:path + **page + pageCount 追加字段**,既有消费方忽略未知
  字段零损)。
- **翻页状态契约**(设计门中1钉死,防实现自猜):
  - **currentPage 成功才提交**:pending 期 `currentPage()`/`currentImage()`
    仍一致地报旧页,opened 回投时二者原子切新页——不存在「页号已到新页、
    像素还是旧页」窗口;页解码失败发 `kDocumentError`(payload 加 page),
    停留旧页,现态不动。
  - **cache miss 翻页发 `kDocumentLoading`**(payload:path + page):
    复用 MainWindow 既有 loading 处理(清 undo 基态、禁用保存/打印/删除
    等动作,`MainWindow.cpp:3389/3416`)——pending 期对旧页的编辑/保存
    入口自动关闭;cache hit 翻页同步发 opened,无 pending 窗口。
  - **翻页自增导航代际**(`m_navGeneration`,翻页语义上就是导航动作):
    在飞旧页 Current 任务软取消;**回投携带 frameKey+navGen 校验**——
    不匹配的迟到结果**只入缓存不发布**(设计门高1:同文件异页 path
    相同,原「path==m_currentPath」校验放行旧页覆盖终态)。连发
    setCurrentPage(1)/(0) 的终态 = 最后请求页,为 §5 必跑用例。
  - **no-op 规则**(设计门二审中1):存在 pending 翻页时,任何
    `setCurrentPage`——**包括目标等于已提交 currentPage 的调用**——都
    作为新导航请求处理(自增 navGen、软取消旧 pending、按缓存命中与否
    走同步/异步);仅「无 pending 且目标 == 当前页」才静默 no-op。
    禁止实现为 `if (page == m_currentPage) return`,否则 pending 期
    「翻回原页」不推进代际,页 1 迟到回投仍会发布。
- 页数来源:`DecodeResult` 追加 `int pageCount = 1`(worker 在 stream 上
  顺手取 `frameCount()`,零额外 I/O),`onFrameReady` 落入 `m_pageCount`。
  会话不持流(现架构 decode 即开即弃,不改)。
- 备选:新事件 `kDocumentPageChanged`——消费方(4 编辑插件)须逐个新增
  订阅才能获得「翻页清中间态」的正确性,漏订即错;复用 opened 则既有
  清理语义自动正确。淘汰新事件。
- 备选:页进 `open(path, page)` 重载——调用方(导航/恢复/拖放/单实例
  转投)全要过一遍页参数,扩散面大且翻页动作语义上不是「打开」。淘汰。

### 2.2 缓存与在飞状态的页 key

**方案(推荐)**:字符串复合 key,**页 0 = 裸 path 不变**:

```cpp
// DocumentSession 内部:
static QString frameKey(const QString& path, int page) {
    return page <= 0 ? path
                     : path + QLatin1String("\n#page:") + QString::number(page);
}
```

- `\n` 在 Windows 路径中非法,天然无碰撞;页 0 保持裸 path ⇒ prefetch
  (永远页 0)、既有测试、负缓存、命中复核、mtime 双取等**全部既有语义位
  零改动**,只有翻页新路径产生复合 key。
- **`FrameEntry` 追加 `int pageCount = 1`**(设计门高2):cache-hit 路径
  (prefetch→open、close→reopen 同步命中,`DocumentSession.cpp:226` 不经
  worker)从条目恢复 `m_pageCount`,否则多页文档命中缓存后翻页 UI 恒禁用
  ——主功能不可达。worker 侧 put 时随 DecodeResult.pageCount 写入;
  随 LRU 淘汰/removeByPrefix/invalidate 自动一致(条目级元数据先例:
  fullSize/downscaled,R1/T4.3 同规)。
- `FrameCache` 追加 `removeByPrefix(const QString& pathPrefix)`(QCache::keys
  锁内遍历,移除裸 path 与其所有 `path+"\n#page:"` 前缀条目);
  `invalidate(path)` 与文件重写检测改调它——文件级失效清全页。
- in-flight/导航代际:in-flight key 用 frameKey(同文件异页可并发,如
  快速连翻);文件代际 `m_generation`/负缓存维持按 path(失效是文件级,
  负缓存只在页 0 打开失败时进入——坏文件整体失败,页级失败不进负缓存,
  防「页 3 损坏拖累全文件 TTL 拒读」,页级失败走 error 事件即可)。
- 备选:结构化 key(`QPair<QString,int>` 或 struct)——FrameCache 全部
  接口与既有调用点(会话/测试)连坐改签名,QCache 换 QHash+自管 LRU 或
  qHash 特化,改动面 ~10 倍于收益。淘汰(FrameCache 是内部件,key 编码
  规则注释锁定即可)。

### 2.3 降采样/ensure-full/编辑链交互

- `currentIsDownscaled`/`requestFullResolution`/`decodeCurrentFullSync`
  语义为「当前帧」——decode 页参数化后自动指当前页,8 入口全尺寸契约
  (R1 §10.6)不变,零新分支。
- 编辑/另存/打印消费 `currentImage()` = 当前页帧,天然正确;快速另存为
  等文件级操作(复制/移动/删除/重命名)按 path 语义不感知页,正确。
- 翻页前未保存编辑:走既有「切图」确认/丢弃路径(MainWindow 切图语义,
  实施时以现行为准,不新增对话框)。

### 2.4 UI 接线

- 菜单「查看」新增「上一页/下一页」QAction(`Ctrl+PgUp`/`Ctrl+PgDn`),
  文档事件启停:`pageCount() > 1` 才启用;翻到边界时对应方向禁用
  (不循环——扫描件语义,首尾回绕反直觉)。
- 状态栏追加「页 x/N」段(JanusStatusBar 既有分段模式),单页隐藏;
  kDocumentOpened 处理器内统一刷新(查询会话 currentPage/pageCount)。
- **loading/error 处理器 page-aware 分支**(设计门二审高1——否则会话
  「页失败停旧页」被 UI 自行清屏拆台):
  - `kDocumentLoading` payload 带 page(翻页产生)⇒ **不清旧画面、不走
    150ms 延迟清屏/加载指示**,仅禁用保存/打印/编辑等危险动作(旧
    undo 基态清理沿用——回投成功后重建);payload 无 page(开图)⇒
    既有全量 loading 流程不变。
  - `kDocumentError` payload 带 page(页级解码失败)⇒ 仅状态栏短提示
    「第 N 页解码失败」,**不 clearImage、不清缩略图、不置错误态**,
    并恢复危险动作启用(旧页仍是有效文档);无 page(文档级失败)⇒
    既有错误态流程不变。
- HUD/信息面板不加页字段(EXIF 是文件级;页尺寸差异经 opened 后
  currentImage 自然反映)。

### 2.5 编辑对话框陈旧守卫升级 (path, page)

既有五个编辑插件对话框(color-adjust/filters/frame/resize/watermark,
如 `ColorAdjustPlugin.cpp:119`)在打开时捕获 `currentPath()`,应用前仅
比对 path 防「切图后陈旧应用」——翻页同 path 可穿透:旧页打开的对话框
结果会经 `ImageEditUiService::applyImage` 应用到新页(设计门二审高2)。

**方案**:守卫捕获升级为 `(path, currentPage())` 元组,应用前双比对
(五处同构 2 行改动;`currentPage()` 已在本片尾插 ABI 面,插件经
IDocumentSession 可查)。翻页后 apply 被拒的行为与既有「切图后 apply
被拒」一致(静默不应用/对话框自带提示,以现行为准)。

**pending 窗口双保险**(三审中1:上述守卫在 pending 期穿透——契约
规定 currentPage() 成功才提交,loading 后 opened 前仍报旧页,旧页
对话框 accept 双比对相等即通过;`applyImage` 防御闸
`MainWindow.cpp:270` 亦只按 path 拦不住同文件异页):

- **applyImage 单点闸 page-aware 化**:`m_shownPath` 旁新增
  `m_shownPage`(帧落地时同步记录);带 page 的 loading 置
  `m_pagePending = true`(对应 opened/error 清)。闸条件升级:
  `(m_shownPath, m_shownPage) != (doc->currentPath(), doc->currentPage())
  || m_pagePending` ⇒ 拒。
- 职责分层:插件侧 (path,page) 守卫挡「翻页**完成后**」的陈旧 apply
  (对话框友好提示层);applyImage 单点闸挡「pending **窗口内**」的
  竞态 apply(最后防线,既有「插件直调防御闸」注释语义的自然延伸,
  所有编辑插件自动受保护,无需逐家改 pending 感知)。
- 备选:守卫带 navGen token 让插件感知 pending——把会话内部代际泄给
  插件 ABI 面,扩散大,淘汰;page-loading 时强关活跃对话框——
  adoptEditorDialog 登记面不保证覆盖全部对话框,且强关丢用户参数,
  淘汰。
- 4 个订阅 opened 清中间态的插件(annotation/redeye/geometry/mosaic)
  不受此项影响(事件驱动 clear,翻页即清,天然正确)。

## 3. 关键接口/类边界

- `core/include/janus/core/IDocumentSession.h`:尾插 3 虚函数(ABI 变更
  → **改导出头,依赖 exe 全量重编**,防陈旧 exe 栈越界 flaky)。
- `core/src/DocumentSession.{h,cpp}`:`m_currentPage`/`m_pageCount` 状态
  (仅 GUI 线程);`decode(path, page, forceFull)` 参数化;`frameKey`;
  `DecodeResult.pageCount`;opened payload 追加字段。
- `core/include/janus/core/FrameCache.h`:`removeByPrefix`(header-only,
  锁内 keys 遍历)。
- `ui/src/MainWindow.cpp`:2 QAction + 状态栏段 + opened 处理器刷新
  (纯胶水,逻辑在会话)。
- 插件 SDK/manifest ABI 版本 bump(尾插虚函数规约,R1 §6.2 同规)。

## 4. 分片计划

| 片 | 内容 | 可独立提交验证 |
|---|---|---|
| T8.1 会话页态核心 | ABI 尾插 + decode 页参数化 + frameKey/removeByPrefix + DecodeResult.pageCount + opened 追加字段 | tDocumentSession 新用例(见 §5);全量构建+ctest |
| T8.2 UI 接线 + E2E | 菜单/快捷键/状态栏 + loading/error page-aware 分支 + 五对话框 (path,page) 守卫 + 切图确认沿用 | tMainWindowSession 翻页用例 + 页失败 UI 用例 + 守卫回归 + E2E 双页 TIFF 真翻;全量构建+ctest |

## 5. 测试计划

- **T8.1(tDocumentSession 扩展)**:双页 TIFF fixture(既有构造先例)——
  ①open→pageCount==2/currentPage==0;②setCurrentPage(1)→opened(payload
  含 page=1)→currentImage 换帧(像素锚点区分页);③翻回 0 缓存命中
  (stats.cacheHit 增、decodeStarted 不增);④setCurrentPage 越界钳制;
  ⑤invalidate 后两页均重解码(removeByPrefix 生效);⑥单页文档
  setCurrentPage(1) 拒绝无事件;⑦降采样 hint 下翻页帧 downscaled 真值
  正确、decodeCurrentFullSync 取当前页全尺寸(像素锚点);
  ⑧**连发 setCurrentPage(1) 后立即 setCurrentPage(0)**:终态 currentPage==0
  且 currentImage 为页 0 像素锚点,晚到页 1 结果不发布(必跑,设计门高1;
  压测 ×10 防弱等待偶合绿);⑨**prefetch→open 命中缓存后 pageCount==2**
  且零解码、close→reopen 同 truth(设计门高2);⑩pending 契约:cache miss
  翻页先收 loading(payload 含 page)、期间 currentPage()/currentImage()
  仍报旧页,opened 后原子切换;页解码失败(fixture 页 1 截断)收 error
  停留旧页。
- **T8.2(tMainWindowSession 扩展 + E2E)**:①单页图两命令禁用、状态栏
  段隐藏;②双页 TIFF 开图→「下一页」启用→触发→状态栏「2/2」→「下一页」
  禁用「上一页」启用;③翻页后编辑插件中间态清理(复用既有 opened 清理
  断言模式);④E2E:真实双页 TIFF 文件开图→Ctrl+PgDn→帧像素换页断言。
  等待就绪用 opened 专属启用动作(防 currentImage 竞态,记忆
  mainwindow-open-then-act-test-race);⑤**页失败 UI**(二审高1):页 1
  损坏 fixture 翻页→状态栏提示、画面保持页 0、保存/打印动作恢复启用、
  无错误态清屏;⑥**对话框守卫**(二审高2):模拟对话框于页 0 捕获
  (path,page)→翻页 1→apply 被拒(可测核心为守卫谓词纯函数;五插件
  UI 层抽验 1 家 + 谓词单测覆盖);⑦**pending 窗口闸**(三审中1):
  页 0 开对话框→cache-miss 翻页(慢解码 fixture)→opened 前
  applyImage→被拒(m_pagePending 闸),opened 后重试仍被拒
  ((path,page) 双比对),画面/撤销栈无污染。
- 全量门:每片 `cmake --build`(Release)+ `ctest -C Release`,Debug 抽验;
  改 IDocumentSession 导出头 ⇒ 全量重建后再跑(ABI 记忆条目)。

## 6. 风险与安全

| 风险 | 级 | 缓解 |
|---|---|---|
| 尾插虚函数 ABI:旧插件二进制装新 host | 中 | manifest ABI 版本 bump 拒载(R1 §6.2 既有机制);仓内插件全源码同仓重编 |
| 改导出头后陈旧测试 exe 栈越界伪 flaky | 中 | 全量重建后跑测(记忆 stale-exe-abi-after-header-change) |
| 快速连翻的在飞竞态(页 A 未落、又翻页 B) | 高→已机制化 | 开跑前软取消 + **回投侧 frameKey+navGen 双校验**(同 path 异页仅 path 校验必漏,设计门高1),不匹配只入缓存不发布;§5 用例⑧必跑 ×10 |
| cache-hit 路径 pageCount 失真(prefetch→open/重开) | 高→已机制化 | FrameEntry 带 pageCount 随缓存恢复(设计门高2);§5 用例⑨ |
| 翻页 pending 窗口对旧页误操作 | 中→已机制化 | cache miss 翻页发 loading 复用既有动作禁用链;currentPage 成功才提交(设计门中1);§5 用例⑩ |
| invalidate 清不净复合 key(前缀误匹配) | 低 | `\n` 分隔符路径非法字符 + removeByPrefix 单测(相似路径 `a.tif` vs `a.tiff` 不互清) |
| 巨型多页 TIFF(千页)状态栏/命令抖动 | 低 | 页数只读展示;setCurrentPage 钳制;无页枚举 UI(非目标) |
| 翻页丢编辑未提示 | 低 | 沿用切图既有确认语义,不新增分支;用例 ③锁行为 |
| opened 复用致某消费方误判「新文档」 | 低 | 消费方已审计(4 插件 clear + MainWindow 基态重建均为翻页正确语义);payload 追加不减字段 |

安全面:无新增外部输入解析;页号全程钳制;复合 key 分隔符不可由文件名
构造(`\n` 非法),无缓存投毒面。
