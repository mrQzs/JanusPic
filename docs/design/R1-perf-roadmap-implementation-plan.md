# R1:性能路线图实施规划(P0 测量 + P1 低风险优化)

> 来源:`docs/技术审核报告-轻量化与Windows原生化评估-2026-07-09.md`(下称「审核报告」)。
> 本文是该报告 P0/P1 项的实施设计:大任务 → 不可再分子任务 → 分片/测试/风险。
> P2 项(WIC/ICC/多页 TIFF/扫描后台化/部署裁剪)列为后续大任务,只粗分片,实施前各自出独立设计片再过 Codex 门。
> 流程:本文过 Codex 设计门(阶段 B)后,按大任务逐片 TDD 实施,每片提交后过 Codex 实现门(阶段 D)。
> **修订记录**:v2(2026-07-09)——Codex 设计门审核(3高方案+2高接口/风险+中低共 14 条)采纳 13 条:QtImageStream 读头化重构、OpenCV 上限改官方机制、FrameEntry 统一元数据、stamp 双取、IImageStream 尾插改为 bump plugin ABI 防护、ensure-full 下沉统一 helper(8 入口清单)、undo 基态覆盖、in-flight token 化+skip 补提、loading timer 带代际、混合片拆分、T2.4 测试清单扩充;部分驳回 1 条(多版本缓存帧→改「大帧直接复用+LRU 管内存」的显式取舍)。
> v3(2026-07-09)——二轮复审(1高1中):OpenCV 上限不生效时的过门方案由「解码后检查」改为「注册点禁用兜底源」+readAll 前 512MB 字节上限;ensure-full 失败语义改为 `EnsureFullResult{image, fullAvailable}`,敏感入口中止+提示,零静默降级。二轮确认多版本缓存驳回可接受,其余修订成立。**设计门通过。**

---

## 1. 背景与目标

审核报告实测结论:切图体验短板不在解码速度,在**策略**——全尺寸解码无降采样、缓存未命中清屏白屏、无任务优先级/取消、失败不缓存;安全缺口是 OpenCV/HEIF 解码无像素上限;且缺 UI 级翻页 harness 与冷启动数据(两处「需要实测」)。

**目标**(全部现有栈内,零新第三方依赖):
- G1 建立可回归的测量:解码/缓存计数器 + UI 级翻页 P50/P95 harness + 人工基线档(冷启动/4K 帧率)。
- G2 连按 50 张无白屏闪烁(保留旧帧 + 延迟加载指示)。
- G3 快速连按时当前图优先、过期任务不白跑(优先级 + 软取消)。
- G4 坏文件不反复重解(负缓存);HEIF/OpenCV/Qt 解码全部有显式像素/分配上限。
- G5 大图按显示尺寸降采样解码(JPEG 走 DCT),编辑/另存/打印/复制/壁纸/撤销语义不受损。

**非目标**(明确不做,防蔓延):
- 不做 WIC/Direct2D/DComp/tile 金字塔/Windows Thread Pool(报告已论证暂缓或 P2+)。
- 不做 ICC 色彩管理(P2 独立设计)。
- 不改 16-bit 精度管线语义(16a~16i 已定型);降采样帧保持源格式(RGBA64 降采样仍 RGBA64)。
- 不动 EventBus 派发模型(仅加线程契约告警)。
- 不做 premul 预转换(审核报告 P1-5):核实后确认缓存帧 `ARGB32` 是编辑/取色真值格式,premul 化改语义;降级为 T1 埋点观测项——实测 `QPixmap::fromImage` 未命中路径 >16ms 再立项「ImageView 持 premul 显示副本」方案。
- 不做同 key 多版本缓存(降采样帧+全尺寸帧并存按需选):全尺寸帧命中后**直接复用**(显示走视图矩阵,无重解成本),内存占用交 LRU 字节预算管理;回到小视口不重解降采样版。这是有意取舍,避免缓存键空间与淘汰策略复杂化。

## 2. 大任务总览与顺序

| 大任务 | 内容 | 片数 | 依赖 | 顺序理由 |
|---|---|---|---|---|
| T1 | 测量基建(计数器+翻页 harness+人工基线) | 2 | 无 | 先测后优,后续任务全靠它出前后对照 |
| T3 | 切图体验(白屏修复+优先级/软取消+全局池上限+EventBus 契约) | 4 | T1(对照) | 小而确定、感知最强 |
| T4 | 缓存与解码安全加固(负缓存+像素上限+FrameEntry/mtime+缩略图代际) | 4 | 无 | 止血安全缺口;FrameEntry 为 T2 打地基 |
| T2 | 解码级降采样(读头化重构+DecodePolicy+接口尾插+ensure-full+放大回清晰) | 6 | T1/T3/T4 | ABI 变更+行为敏感面最大,放小项落定后 |
| T6~T10 | P2:WIC 兜底/ICC/多页 TIFF/扫描后台化/部署裁剪+LTO | 各自立项 | T1~T4 | 实施前各出设计片再过门 |

编号即实施顺序:**T1 → T3 → T4 → T2**(T5 已并入 T1 观测项,编号保留不复用)。

---

## 3. T1 测量基建

### 方案与取舍
- **计数器载体**:进程内 `std::atomic` 计数器挂在 `DocumentSession` 具体类(新增 `struct SessionStats` + `stats()` 只读快照方法)。
  - 备选 ETW TraceLogging:生产可观测性好,但 QTest 无法断言、Windows API 侵入 core、离线跑 ctest 不可见。**淘汰**(P5 发布期再补,计数器与 ETW 不互斥)。
  - 备选 IDocumentSession 尾插 `stats()`:插件/UI 并不消费统计,没必要进 ABI 面。**淘汰**——统计只给测试与 benchmark 用,放具体类即可(tests 已有直接构造 `DocumentSession` 的先例)。
- **harness**:扩展现有 `tests/PerfBenchmarkTest.cpp`(沿用 BenchUtil 中位数纪律),新增 `nav/` 场景组;fixture 用程序生成的多张图目录(噪声生成器批量落盘到 QTemporaryDir,PicTest 不够 50 张)。
- **人工基线**:冷启动 WPR、4K 缩放帧率不可自动化,做成核对清单+记录文档,不进 ctest。

### 子任务(不可再分)
- **T1.1(片 1)`SessionStats` 计数器**:`decodeStarted/decodeFinished/cacheHit/cacheMiss/staleDropped/skipped/decodeMsLast/decodeMsMax`,`onFrameReady`/`open`/`requestDecode` 各埋一行;`fromImageMs` 由 ImageView 在 `setDisplayImage` 记录(QElapsedTimer,debug 日志+测试可读静态)。TDD:构造 DocumentSession(假 registry),open/命中/失效各断言计数。
- **T1.2(片 2)翻页 harness**:`nav/seq-50-cold`(清缓存连开 50 张,报 P50/P95)、`nav/seq-50-warm`(预读落定后连开)、`nav/burst-10`(不等 opened 连发 10 个 open,测收敛)。输出并入 janus-perf.csv。
- **T1.3(人工档,不占片)**冷启动 WPR + 4K 缩放帧率实测 → 记 `docs/perf/2026-07-XX-p0-ui-baseline.md`;顺带核对 `fromImageMs` 数据决定 premul 项去留。

### 测试缝
假 `IImageSource`(可注入延迟/失败/超大头)在测试内实现接口注册进自建 registry——接口全虚,零产品代码改动。

---

## 4. T3 切图体验

### 方案与取舍
- **白屏修复**:`kDocumentLoading` 分支不再立即 `clearImageForReload()`;启动 150ms 单次 QTimer,超时仍未 opened/error 才显示加载指示(旧帧保留);opened/error 到达即停表。
  - **timer 带 token**(Codex 中级采纳):MainWindow 维护 `m_loadingSeq`(每次 loading 事件自增),timer 捕获 `{path, seq}`,timeout 回调校验 `seq == m_loadingSeq` 且当前仍未 opened/error 才动作——防「旧 timer 在新图已 opened 后显示旧加载态」(缓存命中同步 opened 与 queued 事件转发交错的时序)。
  - 边界:首次打开(画布无帧)立即显示加载态(无旧帧可保);`close()`/换目录仍立即清屏;错误态立即替换。
  - 备选「渐隐旧帧」:视觉工程复杂,**淘汰**,150ms 阈值已消除绝大多数闪烁(P95 解码 ~200ms 内)。
- **优先级**:`requestDecode(path, DecodeClass cls)`(`Current`/`Prefetch`),`m_pool.start(callable, cls==Current ? 1 : 0)`(Qt6 `QThreadPool::start` 自带 priority 重载;若签名不符降级自建 QRunnable 子类,不影响设计)。`open()` 传 Current,`prefetch()` 传 Prefetch。
- **软取消(in-flight token 化,Codex 中级采纳)**:
  - `std::atomic<quint64> m_navGeneration`,`open()` 自增;**仅 Current 类任务**捕获提交时代际,worker 开跑首行检查不等则投递 `onFrameSkipped(path, gen)` 回 GUI 后 return。
  - in-flight 从 `QSet<QString>` 升级为 `QHash<QString, InFlight{DecodeClass cls; quint64 navGen}>`(仍仅 GUI 线程读写)。
  - `onFrameSkipped` 清除匹配条目后**检查 `path == m_currentPath`,是则立即补提 Current**——堵死「skip 回投在途时新 open 同路径被去重拒绝→无人解码」的死等竞态。
  - Prefetch 任务不软取消(结果入缓存总有用;且 in-flight 去重共享解码已有实测背书)。Prefetch 在飞时同路径 Current 到达:维持去重(共享在飞解码,完成走 onFrameReady 的当前路径分支正常发 opened,现状语义已正确);损失仅是该任务以低优先级在跑,队列短(≤reach+1)可接受——**不做运行中任务优先级升级**(QThreadPool 无此能力,重投会双解码)。
  - 备选「QThreadPool::clear() 清队列重投」:连预读一起清且丢 in-flight 一致性,**淘汰**。
  - 与既有 per-path `m_generation`(文件失效)正交共存:前者防「切走后白跑」,后者防「文件重写后陈旧帧」。
- **全局池上限**:`main.cpp` 一行 `QThreadPool::globalInstance()->setMaxThreadCount(qMax(2, QThread::idealThreadCount()-1))`。
- **EventBus 线程契约**:`publish()` 首行非主线程时 `qCWarning`(不 assert——当前无违规调用,防未来插件;契约写入 EventBus.h 注释:host 主线程派发,worker 需自行编组)。

### 子任务(片已按 Codex 建议拆独立)
- **T3.1(片 1)白屏修复**:loading 分支 + 150ms 定时器(带 path+seq token)+ 三边界(首开/关闭/错误)。TDD:假慢源(80ms)断言无清屏且加载指示从未显示;慢源(>150ms)断言显示;命中同步 opened 后旧 timer 不动作(token 校验用例);首开无帧立即显示。
- **T3.2(片 2)优先级+软取消**:DecodeClass 参数、原子导航代际、InFlight 结构、onFrameSkipped+补提。TDD:单线程池先投 Prefetch 后投 Current 断言 Current 先完成;burst 连 open 断言 skipped 计数(T1.1)且末图正确显示;**skip 在途+同路径新 open 的补提用例**(死等竞态回归);skip 后同路径可再解。
- **T3.3(片 3)全局池上限**:main.cpp 一行 + 启动断言日志。TDD:轻量(applicationDirPath 测试壳断言 maxThreadCount)。
- **T3.4(片 4)EventBus 线程契约告警**:qCWarning + 头注释契约。TDD:std::thread publish 断言告警(QTest ignoreMessage)。

---

## 5. T4 缓存与解码安全加固

### 方案与取舍
- **FrameCache 值升级为 `FrameEntry`(Codex 中级采纳,替代 side-map)**:

```cpp
struct FrameEntry {
    QImage image;
    qint64 mtimeMs  = -1;   // 解码时文件戳(worker 取)
    qint64 fileSize = -1;
    QSize  fullSize;        // T2 用:原始全尺寸(降采样时 != image.size())
    bool   downscaled = false;
};
// FrameCache: QCache<QString, FrameEntry>,cost 仍按 image 字节
```

  条目级元数据随 LRU 淘汰/覆盖/clear 自动一致,消灭独立 `QHash` side-map 的同步问题。T4 先引入 `{image, mtimeMs, fileSize}`,T2.3 扩展 `fullSize/downscaled`(FrameCache 非导出 header-only,但作为 DocumentSession 成员改布局=ABI 变化→照全量重建纪律)。
- **负缓存**:`DocumentSession` 内 `QHash<QString, FailEntry{int gen; QDeadlineTimer ttl}>`(GUI 线程数据,30s TTL)。`onFrameReady` 失败时登记;`open()` 命中未过期且代际一致 → 直接发 `kDocumentError`(payload 加 `cached=true` 供测试区分)不再解码;`invalidate()` 清除该项。不放 FrameCache(QImage 语义,塞错误态污染职责)。
- **像素/分配上限**:
  - HeifImageSource:`decodePrimary` 在尺寸已知处加 `kMaxHeifPixels = 128MP`(与 TIFF `kMaxDeepPixels` 同口径)超限回 nullptr 走回退链。
  - QtImageSource:`QImageReader::setAllocationLimit(512)`(MB,显式化,不再依赖 Qt 默认值变动)。
  - OpenCvImageSource(Codex 高级采纳,弃「解码后检查」):**用 OpenCV 官方上限机制**——注册源时 `qputenv("OPENCV_IO_MAX_IMAGE_PIXELS", "134217728")`(128MP,imgcodecs 在 imdecode 入口校验,分配前拒绝)。作用域为全进程:4 个 OpenCV 算法插件不走 imdecode(QImage↔Mat 直转),不受影响;batch/convert 若有 imread 路径同受 128MP 保护,合理。**门禁(二轮 Codex 高级采纳):该变量必须实测生效;不生效则在 `registerBuiltinImageSources` 直接不注册 OpenCvImageSource(禁用兜底源,损失仅 PNM 等冷门兜底,根治等 T6 WIC)——「解码后检查释放」不防 OOM,不允许作为过门方案**。另在 `readAll()` 前加输入字节上限 `kMaxOpenCvInputBytes = 512MB`(像素上限管不住编码文件本身过大)。
- **缓存 mtime 校验(值携带+后台复核)**:
  - key 保持 `path`(改 key 需重构全部调用点且 `open()` 快路径 stat 网络盘可能 10ms+,违背命中即时性——备选「key 带 mtime」**淘汰**)。
  - **stamp 双取**(Codex 中级采纳):decode worker 在**解码前后各取一次** `QFileInfo(path)` 的 mtime/size,两次不一致=解码期间文件被改写→结果整体丢弃(worker 返回空,负缓存不登记,onFrameReady 按失败-不缓存处理并可由 watcher/后续 open 重试);一致才随 FrameEntry 入缓存——堵死「旧字节配新戳」。
  - `open()` 命中缓存**立即显示**(快路径不变),随后投一个 Prefetch 级低优先任务后台 stat 比对 FrameEntry.stamp,不符则**仅 `invalidate`(实现门收敛,Codex 高级项)**——自动重开走完整导航路径会异步清撤销/闪 loading/覆盖编辑帧;保守语义下缓存不脏即达兜底目标,当前显示不受打扰,下次导航/watcher 自然拿新帧。「脏态感知的静默刷新」(编辑态跨层查询+reason 事件)记后续遗留。每路径同时只一个校验任务,任务带 navGen 过期即弃。
  - **已知限制(实现门确认)**:stamp=mtime+size,FAT/网络盘 2s 粒度下「2 秒内同大小覆盖」漏检——后果仅为缓存条目多活一阵(保守语义下不影响正确显示路径),内容 hash 成本不值;记录为有意接受。
- **缩略图代际**:`ThumbnailLoader` 加 `std::atomic<quint64> m_generation`,`clearPending()` 自增,worker 捕获提交代际,回投 lambda(GUI 线程)内校验不等则丢弃,不 `emit ready`。

### 子任务(片已拆独立)
- **T4.1(片 1)负缓存**:TDD——假失败源,第二次 open 断言不触发 decode(计数器)且事件带 cached 标;TTL 过期后重试;invalidate 后立即重试。
- **T4.2(片 2)三源像素/分配上限**:TDD——HEIF 构造超大尺寸头 fixture(头合法即可,decodable 检查前拦截);Qt 源断言 allocationLimit 生效(超限图返回 null 走回退);OpenCV 分支按 `JANUS_HAS_OPENCV` 门控:**实测断言 `OPENCV_IO_MAX_IMAGE_PIXELS` 拦截超限图(imdecode 返回空),不生效则本片改为「注册点禁用 OpenCvImageSource」并附禁用回归**(兜底缺位由负缓存+错误态覆盖);readAll 前字节上限用例。
- **T4.3(片 3)FrameEntry + mtime 双取 + 后台复核**:TDD——命中后改写文件,泵事件断言自动换帧;解码期间改写(假源钩子延迟中改 mtime)断言结果被弃;FrameCacheTest 适配 FrameEntry。
- **T4.4(片 4)ThumbnailLoader 代际**:TDD——换目录瞬间旧 gen 缩略图不回投。

---

## 6. T2 解码级降采样(核心,ABI 变更)

### 6.1 前置重构:QtImageSource 读头化(Codex 高级采纳)

现状 `QtImageSource::open()` 打开时即全尺寸 `reader.read()`,stream 只持已解码 QImage(`QtImageSource.cpp:30-36`)——`readFrameScaled` 覆写在此结构上**落不了地**(解码已发生)。重构:

- `QtImageStream` 改持 `filePath`(+读头缓存的 size/format);`open()` 仅 `QImageReader::canRead()`+`size()` 读头,**不解码**;`readFrame()/readFrameScaled()` 内新建 `QImageReader`(setAutoTransform + 可选 setScaledSize)解码。
- **回退语义变化(显式取舍)**:现状「open 内解码失败→返回 null→registry 试下一源」;重构后「读头失败→null→回退保持」,但「读头成功而解码失败」不再回退(registry 已选定,readFrame 空图→kDocumentError)。接受理由:Qt 能读头却解不了的文件,本就属损坏/截断档(负缓存兜底、错误态明确);为其保留回退需在 registry 层缓存全部候选源,复杂度不成比例。**淘汰**备选「readFrame 失败重入 registry」。
- 顺带收益:`open()` 变轻(读头 ~ms 级),多消费点(缩略图/对话框预览)不再隐式全解。

### 6.2 接口与 ABI(Codex 高级采纳,修正兼容性声明)

`IImageStream` 尾插带默认实现的虚函数:

```cpp
// IImageSource.h(尾插;默认实现=全解后缩,保证所有源语义可用)
virtual QImage readFrameScaled(int index, const QSize& targetSize) {
    QImage full = readFrame(index);
    if (full.isNull() || targetSize.isEmpty()
        || (full.width() <= targetSize.width() && full.height() <= targetSize.height()))
        return full;
    return full.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}
```

- **ABI 事实(不声称二进制兼容)**:`IImageStream/IImageSource` 是插件可实现的 provider 接口——旧头编译的外部源插件 vtable 无新槽,新 core 调 `readFrameScaled` 即越界。防护:**bump 插件 ABI 字符串**(`janus_plugin_abi()` 原 `janus-plugin-1.x` → `janus-plugin-2.0`),`PluginManager::isCompatibleAbi` 拒载旧编插件;仓库内 20 个插件随本片同库重编,零额外成本;当前外部格式源插件生态为零,破坏面为空。
  - 备选 A「独立 `IScaledImageStream` + dynamic_cast」:免 bump,但跨 DLL RTTI 依赖+调用点分叉(cast 失败走 readFrame+scaled),复杂度更高;记录为将来「不便 bump ABI 时」的替代路径。**本轮淘汰**。
- **IDocumentSession 尾插方向性(措辞修正)**:host 新 + 插件旧(只调旧槽)= vtable 前缀安全;插件新(调新槽)+ host 旧 = 不兼容,由 manifest ABI/版本把关。本轮尾插:`setViewportHint(QSize)` / `bool currentIsDownscaled() const` / `void requestFullResolution()`。
- **ABI 纪律**:改导出头的每片(T2.2/T2.3/T2.4)提交前全量 `cmake --build` + 全量 `ctest -C Release`(记忆 stale-exe-abi-after-header-change)。

### 6.3 决策核心与会话接线

```cpp
// core:DecodePolicy.h(新,header-only 纯函数,TDD 主体)
struct DecodeDecision { enum Action { FullSize, Scaled, Reject } action; QSize target; };
DecodeDecision chooseTarget(QSize full, QSize viewportPhysPx, qint64 hardMaxPixels);
// 规则:full 无效→FullSize(交回退链);w*h 超 hardMaxPixels(默认 512MP,乘法防溢出)→Reject;
// 逐级 /2 直到 ≤ 2×viewportPhysPx(保 2 倍放大余量);未触发→FullSize;viewportPhysPx 空→FullSize(向后兼容)。
```

`DocumentSession::decode()` 流程:`open stream → stream->size()(读头)→ chooseTarget → readFrameScaled / Reject`。Reject 走 `kDocumentError`(message="image too large")+ 负缓存。viewport hint 存 atomic 宽高(MainWindow 在启动/resize/DPR 变化时喂 `viewport()->size() * devicePixelRatioF()`;DPR 变化经既有 event() 通道,记忆 devicepixelratiochange-not-in-changeevent)。降采样结果随 `FrameEntry{fullSize, downscaled}` 入缓存(T4.3 已建结构)。

### 6.4 全尺寸语义保护:ensure-full 统一 helper(Codex 高级采纳,弃「调用方自觉」)

**事实**:像素外流/编辑入口并非独立读原文件——`onSafeSaveAs`(`MainWindow.cpp:2490`)、`onQuickSaveTo`(`:2571`)、打印当前页 `orientedImage()`(`:2540`)、复制图像(`:3619`)、壁纸(`:3804`)均从 view 取帧;插件经 `IImageEditUiService::currentImage()` 同步取图(`ui/include/janus/ui/IImageEditUiService.h:19`,实现 `MainWindow.cpp:243`,如 ConvertPlugin 直接消费);undo 基态在 opened 后用 `currentImage()` reset(`:3216`)。

**方案:MainWindow 单一同步 helper,所有出口收敛**:

```cpp
// MainWindow 私有;返回可安全外流/进编辑的帧 + 是否全尺寸
struct EnsureFullResult { QImage image; bool fullAvailable; };
EnsureFullResult ensureFullCurrentImage();
// 实现:doc->currentIsDownscaled()==false → {现帧, true};
// 否则:忙光标 → session 同步全尺寸解码(decodeFullSync,像素上限仍生效)
//       → 成功:更新 currentImage/FrameEntry(覆盖降采样帧)→ m_view->setImage(保持视图变换)
//         → m_undoStack->reset(新基态) → {全帧, true};
//       → 失败(超限/损坏):{现帧, false} —— 不得当成功传下去。
```

- **失败语义(二轮 Codex 中级采纳,弃「静默返回现帧」)**:`fullAvailable=false` 时,**语义敏感入口(另存/快速另存/打印/复制/壁纸/编辑服务)中止操作并向用户提示**(「原图无法完整解码,已取消以避免输出缩小图」;打印/复制可提供「仍用当前显示尺寸」的显式确认降级),绝不静默把降采样帧当全图输出——与验收 6 一致。undo 基态在失败时维持现帧基态(仅显示用途,不外流)。
- **同步而非异步**(取舍):编辑/导出是重操作,忙光标下同步全解(24MP JPEG 实测 60~200ms)可接受;异步 ensure(等 opened)引入重入/事件泵/取消交互复杂度,**淘汰**。`decodeFullSync` 为 DocumentSession 具体类方法(不进 ABI 面),GUI 线程直调 `decode()` 内核(绕线程池)。
- **接入点(8 处,T2.4 逐一落地并测试)**:①IImageEditUiService::currentImage 实现 ②onSafeSaveAs ③onQuickSaveTo ④打印当前页 ⑤复制图像 ⑥壁纸 ⑦undo 基态(经 helper 内 reset 覆盖) ⑧编辑对话框入口(经 ①自然覆盖)。
- **文档契约**:外部插件绕过 `IImageEditUiService` 直取 `ICoreContext::document()->currentImage()` 的,**不保证全尺寸**——契约写入 IDocumentSession.h 注释(「显示帧可能为降采样,像素级消费用 IImageEditUiService 或检查 currentIsDownscaled」),并在 T2.4 加契约说明测试(标注性断言)。

### 6.5 放大回清晰

ImageView `zoomChanged` → MainWindow 检查 `zoom > 已解码倍率`(由 FrameEntry.fullSize 与帧尺寸推得)→ 500ms 防抖 → `requestFullResolution()`(异步,复用 Current 优先级+代际);完成经 opened 替换帧,**替换路径必须保持视图变换**(实施时核对 setImage 的 refit 行为,必要时加「保持缩放中心」分支——邻接既有「悬浮层随内容漂移」修复区,其回归用例必须过)。全尺寸帧 put 覆盖降采样帧(见 §1 非目标末条取舍:此后命中大帧直接复用)。

### 子任务(6 片)
- **T2.1(片 1)`DecodePolicy::chooseTarget` 纯函数**+全边界 TDD(无效尺寸/乘法溢出/恰好 2×/超 hardMax/纵横比不变/hint 空)。
- **T2.2(片 2)QtImageSource 读头化重构**(不含新接口):open 只读头,readFrame 内建 reader;回退语义变化的回归(损坏文件仍报错、SVG/TIFF 让位不变)。TDD:open 后无解码痕迹(耗时断言或探针);readFrame 语义等价既有用例全绿;**全量重建验证**。
- **T2.3(片 3)`readFrameScaled` 尾插 + ABI bump + QtImageStream 覆写 + 会话接线**:setViewportHint(atomic)+ decode 流程 + FrameEntry 扩展 fullSize/downscaled + Reject→错误/负缓存 + `janus-plugin-2.0` bump(20 插件同库重编)。TDD:大 JPEG 断言输出尺寸=target 且耗时<全解(宽松 0.8×);PNG 走默认实现语义等价;hint 空→全尺寸;Reject 事件;PluginManager 拒载旧 ABI 字符串用例(fixtures 已有 tPluginBadAbi 先例)。
- **T2.4(片 4)ensure-full helper + 8 入口接入**:TDD 逐入口——降采样态触发编辑命令断言拿到全尺寸;SafeSave/QuickSave 输出字节=全尺寸;打印/复制/壁纸取帧全尺寸;**编辑→undo 回全尺寸基态**;IImageEditUiService 同步返回全尺寸;**helper 失败(上限拒绝)时敏感入口中止且无输出产物(fullAvailable=false 分支专项用例)**。
- **T2.5(片 5)放大回清晰**:防抖+requestFullResolution+替换保持视图变换。TDD:放大超阈值泵事件断言帧被替换且变换保持;悬浮层定位回归。
- **T2.6(片 6)ThumbnailLoader 改用 readFrameScaled(edge×DPR)**:TDD:缩略图输出尺寸断言;大图目录缩略耗时下降(benchmark 场景,不进门禁)。

## 7. 测试计划(通用)

- 全部片:先红后绿;`ctest -C Release` 全量绿为质量门(多配置生成器,记忆 build-test-release-config);改导出头的片(T2.3/T2.4)必须全量重建后再跑。
- 测试缝:假 IImageSource(注入延迟/失败/超大头/解码中改写钩子)注册进测试自建 registry——接口全虚,零产品代码改动;GUI 断言走 offscreen(记忆 manual-qtest-exe-env:优先 `ctest -R`,直跑 exe 补 PATH/QT_QPA_PLATFORM/QT_PLUGIN_PATH 三件套)。
- 性能断言只进 tPerfBenchmark(不进门禁),功能断言进各单测(门禁)。
- 回归重点:既有 125+ 用例全绿;T2 后重点回归 16-bit 管线用例(降采样保格式)、悬浮层定位用例(setImage 替换帧路径)、拖放/会话恢复(读头化后 open 语义)。

## 8. 风险与安全

| 风险 | 等级 | 缓解 |
|---|---|---|
| 降采样帧外流(编辑/另存/打印/复制/壁纸/undo) | **高** | ensure-full 统一 helper 收口 8 入口(§6.4),逐入口契约测试;绕行直取者文档契约标注 |
| IImageStream 尾插对旧编插件越界 | 高 | bump `janus-plugin-2.0` 拒载;仓库内插件同库重编;备选 IScaledImageStream 记录在案 |
| 改导出头 ABI → 陈旧 exe 栈越界伪装 flaky | 高 | 全量重建纪律写进每片验收(记忆已有) |
| QtImageSource 读头化改变回退语义(读头成功解码失败不再回退) | 中 | 显式取舍(§6.1);损坏文件回归用例;负缓存+错误态兜底 |
| skip 回投在途 + 同路径新 open 死等 | 中 | onFrameSkipped 清条目后 path==currentPath 即补提 Current(T3.2 专项用例) |
| 150ms 定时器与命中同步 opened 竞态 | 中 | timer 带 path+seq token,timeout 校验(T3.1 专项用例) |
| 解码期间文件改写→旧字节配新戳 | 中 | stamp 解码前后双取,不一致弃帧(T4.3 专项用例) |
| OPENCV_IO_MAX_IMAGE_PIXELS 在本构建不生效 | 中 | T4.2 实测确认;不生效则注册点禁用 OpenCvImageSource(不允许无保护方案过门),根治在 T6 |
| ensure-full 失败(超限/损坏)时降采样帧外流 | 中 | EnsureFullResult 带状态;敏感入口中止+提示,失败分支专项用例 |
| mtime 后台校验在网络盘慢 → 低优先级任务堆积 | 低 | 校验任务带代际过期即弃;每路径进行中只一个 |
| setViewportHint 未喂(旧调用方/测试) | 低 | hint 空 = FullSize,行为向后兼容 |
| QThreadPool priority 重载可用性 | 低 | Qt 6.10 具备;不符则自建 QRunnable 子类 |

## 9. 后续大任务(P2,占位,实施前各出设计片)

- ✅ **T6 WicImageSource + OpenCV 退 core**(已完成,2026-07-10,5 片):
  设计片 `docs/design/T6-wic-image-source.md`(三审过门,一审 4 条+二审
  2 条全采纳);实施 e5bef35..(T6.1 COM 调用级 ComCallGuard RAII(复核
  修正弃 thread_local:DLL TLS 析构 loader lock/借用 STA late release)、
  T6.2 解码核心(三分支格式映射:float 归一/16bpc 直通/straight BGRA;
  readFrameScaled 三分支契约并收口 QtImageSource 旧 override+EXIF 轴向
  修正)、T6.3 注册接线(E2E 回退链+400MP 声明头分配前拒绝+HEIF open
  阶段拒超限)、T6.4 TiffImageSource 32F float 直读(设计门一审高级项
  承接:TIFF 到不了兜底,专用源内两遍 strip/tile 归一,E2E 直通此前
  任何时代不可达;复核补块级缓冲上限防畸形 tile 声明 OOM)、T6.5
  OpenCV 退 core(删死代码 −614 行,DLL 拷贝消费方自取,15 处 PATH
  注入收敛,dumpbin 零 opencv 依赖)。原「PBGRA 单拷贝」按缓存真值
  语义定案为 straight BGRA(设计 §2.3)。
- ✅ **T7 ICC→sRGB 入 worker**(已完成,2026-07-10,2 片+2 轮复核修正):
  设计片 `docs/design/T7-icc-to-srgb-worker.md`(四审过门:一审 5 条
  1高2中2低/二审 2 条/三审 1 句全采纳)。**产品语义定案:工作真值 =
  sRGB**(广色域→sRGB 单向归一,convert 四空间导出=输出标定,看图器
  定位)。实施 f7f3e19..a1c7f15——T7.1 decode() worker 帧后归一(格式
  白名单跳灰度勿用 isGrayscale() 遍历像素;no-op 恢复 original 快照;
  不变量:目标 RGB 帧归一后 sRGB,无 profile 帧按 sRGB 语义消费元数据
  可空;RGBA64 保位深 A1 零触碰;32F 豁免),stub 注入主锚 5 用例+
  PNG E2E 自适应;T7.2 专用源提取(TIFF ICCPROFILE tag 整数路径/WIC
  遍历 ColorContexts 取首个 Profile 型——复核修正:Exif 枚举型在前的
  相机产物曾漏提取/HEIF ICC+nclx 白名单仅 Display-P3,HDR 不设不转),
  TIFF 文件锚 E2E:AdobeRGB TIFF 开图缓存真值 sRGB 像素==独立参照。
  灰度用例复核修正:RGB 空间设不进 Grayscale16,改灰度构造真覆盖。
  168/168 ctest 绿。人工档:广色域样张目测比对(记 docs/perf)。
- ✅ **T8 多页 TIFF 翻页 UI**(已完成,2026-07-10,2 片+2 轮复核修正):
  设计片 `docs/design/T8-multipage-tiff-paging.md`(四审过门:一审 2高1中/
  二审 2高1中/三审 1中全采纳)。实施 390ebbd..1710466——T8.1 会话页态
  核心(ABI 尾插 pageCount/currentPage/setCurrentPage;页0=裸 path 复合
  缓存 key 既有语义位零改动;回投按 pending 页匹配发布——设计原 navGen
  校验被实现推演证伪并经审核独立确认:prefetch 共享解码会死等;
  FrameEntry 带 pageCount 供 cache-hit 恢复;页级失败不入负缓存停旧页;
  fullRefresh 分支保清晰化语义);T8.2 UI 接线(查看菜单上一页/下一页
  Ctrl+PgUp/PgDn+状态栏页 x/N+loading/error 页级轻分支不清屏+applyImage
  页闸 m_shownPage/m_pagePending+五编辑对话框 (path,page) 守卫)。复核
  修正:stamp 复核「发起即必完成」(翻页代际曾杀死文件级新鲜度兜底且
  补发被去重挡)、invalidate 补提 pending 翻页(防死等)、页 error undo
  基态用画布真值、**ABI bump janus-plugin-2.2**(新插件+旧 host 方向由
  版本门控把关,57 文件)。168/168 ctest 绿;E2E 真双页 TIFF 全链。
- ✅ **T9 目录扫描后台化 + 排序键预取**(已完成,2026-07-10,2 片+2 轮
  复核修正):设计片 `docs/design/T9-async-directory-scan.md`(四审过门:
  一审 2高3中——范围收窄仅 setCurrent 后台化 refresh 恒同步/isScanning
  尾插/新 topic scanCompleted/seed 契约收紧/测试注入点;二审 1高1中1低
  ——目录 seed 完成开首图/refresh 排水/措辞;三审 1 句)。实施
  980e2db..9027810——T9.1 排序键预取(Entry{path,fileName,mtimeMs,size}
  一次取 entryInfoList 已填充 stat,排序过滤纯内存——此前 comparePath
  每比较重构 QFileInfo=O(n·log n) 次 stat,万张网络盘 mtime 排序灾难级;
  invalid mtime 映射 LLONG_MIN 保比较语义);T9.2 扫描后台化(合法 seed
  同步单条视图即看,独立单线程池+代际防护,scanCompleted 事件;
  MainWindow:目录 seed 完成开首图/空目录空态、错误态守卫不回填缩略图、
  四多图入口 pending 队列 drainPendingScanActions 两挂点排水、邻居预读
  完成事件补做;扫描中同步 refresh 作废在飞并同步发事件排水)。复核
  修正:pending 绑定(入口清+isScanning/dirPath 双守卫)、排水移文档
  有效态防旧画布打印、注入 executor 析构契约。26 nav 用例(6 注入执行
  器确定时序)+3 UI 测试时序适配;168/168 ctest 绿。
- ✅ **T10 部署裁剪 + LTO + OpenCV 插件延迟加载**(已完成,2026-07-10,
  3 片):设计片 `docs/design/T10-deploy-trim-lto.md`(三审过门,一审 4 条
  +二审 2 条全采纳);实施 de2b7c4..9f834aa——T10.1 部署裁剪(windeployqt
  `--no-system-dxc-compiler` 剔 dxcompiler/dxil −15.1MB;OpenCV 门控库
  收缩 core+imgproc,无主 imgcodecs/libpng16 −3.5MB;双 zlib 同版 1.3.1
  定案保留,raw_r import 写死勿删;验证:删净重建不回位+真机冒烟+166 绿),
  T10.2 OpenCV delay-load(janus_delayload_opencv helper,DLL 名自 find
  变量 basename;4 插件+6 测试挂载,palette 仅 core;tOpenCvDelayLoad
  复刻 PluginManager 加载面断言「加载+创建不拖模块」+可达性,三处清单
  同源;真机对照:启动模块表 opencv/mkl/tbb 从必载变零载,~77MB 映射
  离开冷启动;零 LNK4199),T10.3 janus 二进制 Release IPO/LTO
  (JANUS_ENABLE_LTO 开关+check_ipo_supported+helper 统一挂点,作用面
  4 模块+20 插件+exe,测试目标不开;体积 core −3%/插件 −26KB)。
  分发体积 130→~111MB;「OpenCV 换实现 −77MB」明示非目标,独立立项
  待质量对齐论证(设计 §2.4)。
- ✅ **T11 OpenCV 换实现 −77MB 全退场**(已完成,2026-07-10,片0-8 全落地,
  每片 TDD+实现门):设计片 `docs/design/T11-opencv-replacement.md`(三审
  过门)。libs/imgkernel 静态库自研核:分离重采样 4 档(Nearest cv floor
  口径/Bicubic A=-0.75/Lanczos4,8U 11-bit 定点末 tap 补差+16U float,行环
  缓冲)、仿射 Lanczos4 旋转(33 相位归一 LUT,90° 双位深与 cv 逐位一致)、
  kmeans++(cv SPP_TRIALS=3 贪心+空簇最大簇迁移对齐)、CLAHE(D65 float
  Lab,插值几何 x/tileW−0.5 cv 同款)、SSR(boxes-for-gauss,REFLECT_101)。
  对照层全绿留档 `docs/perf/2026-07-10-opencv-replacement-ab.md`(resize
  58~125dB/旋转 61dB+~逐位/kmeans ΔE=0/CLAHE 46dB/Retinex 0.9998);5 处
  OpenCV QSKIP 摘除,Debug 全功能。退场:CMake 门控/拷贝/delay-load 全删,
  删净重建 opencv*/mkl*/tbb* 零残留 + dumpbin 4 插件 imports 干净 +
  168/168 ctest 绿。**分发面实测 44.7MB**:OpenCV 四件 77.0MB 全部消失
  (−77MB 兑现);与设计验收 ≤40MB 的差额系 130→111 基线为圆整估算
  (审核报告附表逐项和实为 ~139),44.7MB 与逐项对账自洽,无 OpenCV 系
  残留。遗留:resize(11×)/旋转(17.7×)标量核的行块并行优化片,另行
  小项立项。
- ✅ **T12 resize/rotate 行块并行**(已完成,2026-07-10,2 片,双门):
  设计片 `docs/design/T12-rowband-parallel.md`(三审过门,一审 1高4中1低
  /二审 1中1低/三审 3低全采纳)。imgkernel 私有 ParallelFor 基建
  (plannedChunks 纯决策 hw 注入 + parallelForRows std::thread 现起,
  与 Qt 池正交),rotate 条带化(纯 gather)+ resample 三核(smooth
  条带私有 ring 主线程预分配/nearest 共享 xmap);公共 API 加 workers=0
  尾参,调用面零改动。**并行与串行逐位一致**(测试硬断言,T11 A/B 结论
  自动继承)。6MP 实测:resize Lanczos4 80.8→12.1ms(6.7×)、旋转 45°
  879.7→122.9ms(7.2×),24MP 旋转外推 ≈0.5s(T11 预算 ≤3s 兑现),
  留档 `docs/perf/2026-07-10-t12-rowband-parallel.md`。

## 10. 验收标准(本轮 T1~T4+T2 全部完成时)

1. 全量 `cmake --build`(Release)+ 全量 `ctest -C Release` 绿。
2. `nav/seq-50-cold` P95 相对 T1 基线下降 ≥30%(24MP JPEG 目录,降采样生效档);`nav/burst-10` 收敛为末图且 skipped>0。
3. 连按 50 张录屏无白屏闪烁(人工核对,记 docs/perf)。
4. 坏文件目录连切无重复解码(计数器断言)。
5. 构造超大图(>512MP 头)不 OOM,显示明确错误态;OpenCV 兜底 128MP 上限生效(或记录回退方案)。
6. 编辑/另存/打印/复制/壁纸/undo 在降采样态下全部输出全尺寸;全尺寸不可得时敏感入口中止并提示,零静默降级输出(8 入口契约测试 + 失败分支用例)。
