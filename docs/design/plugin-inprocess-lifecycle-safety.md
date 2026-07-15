# 插件 in-process 生命周期安全:owner-authoritative 注册 · drain 闸 · 异常边界(设计 v3,降范围)

> 规划:外部架构审查 H2/H4 的正解(in-process 可信插件)| 状态:设计 v3(2gate 阶段 A,前身 plugin-ecosystem-abi-isolation.md 经两轮 Codex 设计门,降范围后聚焦)
> 由来:用户先选「开放第三方生态」,两轮设计门(共 35 项发现)揭示完整生态=多轮设计+数周实现的系统工程。**降范围**:本设计只做 in-process(一方可信插件)的 H2/H4 闭合;第三方生态(工具链指纹门 / 子进程隔离 / IPC 硬化)移长线路线图另立(见 §8)。
> 采纳的关键设计门发现:H1 归属回滚必须注册表权威(非代理旁路)· H3 priority() 预取缓存 · H4 drain 线性化状态机 · H5 源/流全对象图 + 命令变更监听器归属 · H6 服务裸指针保守 pin · M1 catch 覆盖快照复制+dispatch · M2 noexcept C 导出。

## 0. 实现范围:最小务实版(用户定案)

三轮设计门(共 54 项发现)确认:把 in-process 修复做到「可加载不可信代码」的可证安全度=多周级系统工程。但**当前 app 不做运行期热卸载**(`setPluginEnabled` 仅影响下次 `loadAll`,`unloadAll` 只在关停期)、**插件全一方可信、随主树全量重编**、且**当前无任何插件经 `imageSources()->registerSource` 注册源**(CoreContext 内建)。据此**本轮只实现能关掉审查具体 bug 的最小子集**:

- **做**:①`initialize()` 失败/抛异常时按 owner **回滚本插件已成功注册的命令/服务/事件订阅**(记成功项——id 冲突的失败注册不记、故不误删他插件,修 H2);②`create/initialize` + **命令 trigger/事件 publish 回调** + **解码 worker/sync/registry::open** 异常边界 + `JANUS_PLUGIN_EXPORT` create noexcept(修 H4 terminate)。
- **不做(移长线,§8;仅运行期热卸载/不可信/第三方源 才需要)**:drain 线性化闸(§3.2)、源/流对象 pin(§3.3)、服务依赖图/永久 pin(§3.4)、`IImageSourceRegistry::unregisterSource` 及 ABI 2.3 升版(当前无插件注册源,命令/服务/订阅均有现成 unregister,**本轮不改 ABI**)、指纹门/子进程/IPC。
- **明确留档的残余**(可信下不触发):运行期热卸载正在执行的插件回调不排空;服务 iface 跨插件冲突时回滚不精确;代理记账在极窄容器分配抛出窗口非事务——三者随开放生态补齐。

下文 §3 全量 in-process 严格设计保留为参照;**实现以本节为准**,分片见 §5「最小务实版分片」。

## 1. 背景与目标

- **H2**:插件 `initialize()` 半途失败,宿主只 `destroy` 不回滚;已注册命令/服务/订阅/图像源捕获已析构 `this` → 悬空回调 UAF。且「简单调 `shutdown()`」被证伪(id 冲突时无条件注销掉前一插件同 id 命令)。**在飞回调**(trigger/publish 已复制的 `std::function`)还能越过插件析构继续执行。
- **H4**:`create/initialize/activate/shutdown` 及**命令/事件回调**、`IImageSource/IImageStream` 各方法、解码 worker、`ImageSourceRegistry::open` 无异常边界,抛出即穿透 `main` → `std::terminate`。

**目标**:in-process 可信插件下**彻底闭合 H2/H4**——注册可按插件权威回滚、在飞回调排空后才析构、所有插件 ABI 调用点异常隔离不 terminate。ABI `2.2→2.3`(一方 20 插件随主树全量重编)。

**非目标(移长线,§8)**:工具链指纹门、子进程 `execution_policy`/IPC 硬化、第三方信任策略、签名/权限沙箱。本设计**假设全部插件为一方可信、随主程序同工具链编译**(故不需指纹门、owner 不需防伪造——但接口仍把 OwnerHandle 设计成**宿主注入、插件拿不到**,为将来第三方留门且顺带更干净)。

## 2. 现状核实(grep 实证)

- `CommandRegistry`:`registerCommand` **先插入再调可抛监听器**(:19/22);`trigger` **复制 `std::function` 解锁后同步执行**(:50/52,在飞不可撤);`onCommandRegistered/Unregistered` 监听器**无 token 无退订**(CommandRegistry.h:37)。
- `ServiceLocator`:`registerServiceVoid` 返回 void、同 iface **覆盖**(:10);`unregisterService` **无条件删**(:20);`getServiceVoid` 返 `void*`,**无 acquire/release**。
- `EventBus`:`subscribe→SubscriptionId`;`publish` **复制订阅快照后调用**(:48,在飞不可撤)。
- `IImageSourceRegistry::registerSource(shared_ptr)` 返 void、**无 unregister**;`open` 循环调 `canHandle/open`,`registerSource` 后按 `priority()` **排序时才调插件**(:11/15);`open()` 返回的 `IImageStream` 之后仍被调 `size/frameCount/readFrame`(IImageSource.h:42),生命周期长于 open。
- 关停:`main.cpp:88/154` 在 `MainWindow` 存活时显式 `unloadAll`。
- `activate/unloadAll` 已有 try/catch;`create/initialize` 无。

## 3. 方案与取舍

### 3.1 owner-authoritative 注册(修 H2 半提交,发现 H1/H2/H3/H5)

**归属是注册表内的权威事务,不是代理旁路日志。** 四注册表各维护**权威 `OwnerHandle → {RegistrationId}` 索引(表内、持表锁)**,并提供 `rollbackOwner(OwnerHandle) noexcept`。新增虚函数放在**宿主内部 `IOwned{Command,Service,EventBus,ImageSource}Registry`**(不在插件可见接口上——OwnerHandle 由宿主的 `ScopedPluginContext` 注入,插件拿不到、无从伪造)。SDK 侧插件调用的旧方法(`registerCommand` 等)由 `ScopedPluginContext` 转调带 owner 的内部方法。

- **原子提交**:插入 + owner 索引建账在**同一把锁内**提交。返回不可复用的 `RegistrationId`(表内自增 + owner 世代)。回滚是 `registry.rollbackOwner(handle)` **在表内**按权威索引逐项撤销——**不依赖代理侧 token 列表**(代理容器扩容抛异常也不留半提交,H1)。代理的 token 只用于插件**显式**注销的入参。
- **注册后通知隔离**(H1/M1):`onCommandRegistered` 等监听器在提交后逐个 try/catch,**不改提交结果**;通知本身也是插件回调面,须包 catch。
- **priority() 预取**(H3):`registerSourceOwned` 在**改容器前**调一次插件 `priority()` 并缓存成不可抛排序键,持锁时只插 `{token, owner, source, cachedPriority}`,**排序不再调插件代码**;补测「原表内容+顺序逐项不变」。
- **冲突=拒绝非覆盖**(Service):`tryRegisterService(owner, iface, svc)→Result` 同 iface 已存在则拒绝(不覆盖、不误删)。
- **注销按 token+owner 世代**(H2/H6-round1):所有 unregister 经代理、只接受本 owner 的 token;底层按 RegistrationId+owner 世代比对,A 注销后 B 复用同 id、A 回滚不误删 B。

### 3.2 drain(排空)生命周期闸(修在飞 UAF,发现 H4)

每 owner 一个**线性化状态机**:`{State(Open/Closing/Closed), activeCallCount}`,`tryAcquire`/`beginClose` 在**同一 mutex** 上线性化,`condition_variable` 等待。

- 代理**包装每个插件回调入口**(命令 trigger、事件 handler、`IImageSource` 全方法、`open()` 返回的 `IImageStream` 全方法)——进入 `tryAcquire`(Closing 则拒绝/降级),退出释放并 `notify`。
- **卸载序**:`beginClose`(原子置 Closing)→ `registry.rollbackOwner(handle)`(挡新调用)→ `wait activeCallCount==0`(condvar,**带 deadline;超时则保插件存活、标 unload-deferred/error,绝不超时后 destroy**,L2)→ 才 `destroy`。
- **自卸载防死锁**(H4):回调内触发自身卸载时,检测**当前线程已持本 owner lease** → 卸载拒绝或异步延后(不在持自己 lease 时等自己归零)。

### 3.3 源/流全对象图 + 命令变更监听器(发现 H5)

- `ScopedPluginContext` 注册时把插件 `IImageSource` 存入 **owner-aware 包装器**(`canHandle/supportedExtensions/name/priority/open` 全经 lease+catch);`open()` 返回的 `IImageStream` 也包成 owner-aware(`size/frameCount/readFrame/readFrameScaled` 全经 lease)——**整个 stream 生命周期 pin owner**,卸载须等所有活 stream 释放。
- `onCommandRegistered/Unregistered` 变更监听器**归属化+token 化**(经代理注册、随 owner 回滚),或在代理上**明确拒绝**该 API(插件不得留捕获 `this` 的永久监听器)。取舍:MVP 先**拒绝**(一方插件不用该 API),记 token 化为后续。

### 3.4 服务裸指针保守 pin(发现 H6)

`getServiceVoid` 只返 `void*`、无 acquire/release,无法知道消费者何时不再用。保守规则:**服务一旦被任何宿主/插件 `get()` 消费,其 provider 插件即永久 pin**(不可热卸载),直到关停期按 **provider/consumer 逆拓扑屏障**(先毁消费者与 worker、再毁 provider)统一卸载。热卸载路径**禁止卸载有消费者的 provider**(记依赖)。文档明示「服务不支持热卸载」。

### 3.5 异常边界(修 H4,覆盖全调用面,发现 M1/M2)

- 生命周期:`create/initialize/activate/shutdown/deactivate` 全 try/catch;`initialize` 抛→§3.1 `rollbackOwner` + §3.2 drain + destroy + Error + continue。
- 回调面:代理包装命令 trigger / 事件 handler / 源/流方法——**catch 覆盖「快照复制 + dispatch」全过程,不只 `handler()` 一行**(M1)。
- **noexcept C 导出**(M2):`janus_plugin_create() noexcept` 内部 catch→null;`destroy() noexcept` 内部 catch→记日志;`abi() noexcept` 返静态定长 POD 版本描述符。**不依赖异常穿 `extern "C"` 再宿主 catch**(MSVC `/EH` 对 `extern "C"` 展开有特定假设)。
- 解码:worker(DocumentSession.cpp:152)/`decodeCurrentFullSync(:460)` try/catch → 带 error 的 DecodeResult 经 `onFrameReady` 回投(清 m_inFlight+发 document.error,不留卡死 loading);`ImageSourceRegistry::open` 单源捕获跳过。

## 4. 关键接口 / 类边界

**可测纯核心(离线单测,注入假回调/假插件)**
- 四注册表**事务原语 + 权威 owner 索引 + rollbackOwner + priority 预取 + 冲突拒绝**。
- **drain 闸**(线性化状态机 + lease + 自卸载检测)。
- 覆盖 §6 全失败窗口。

**宿主胶水(集成/E2E)**
- `ScopedPluginContext`(注入 OwnerHandle、路由到 owned 注册表、lease+catch 包装回调、源/流包装器)。
- `PluginManager` loadAll:create/init 异常边界 + `rollbackOwner` 失败回滚 + drain 卸载。

**ABI 变更(2.2→2.3,append-only,全量重编)**
- 宿主内部 `IOwned*Registry`(不在插件 ABI 面)+ `IImageSourceRegistry` 追加 `registerSourceOwned/unregisterSource`(插件可见,append-only)。`IPlugin` C 导出 noexcept 化 + abi 串升 2.3。全量 sed 升版 + dumpbin 验 + 依赖 exe 全量重编([[exported-fn-signature-abi]] [[stale-exe-abi-after-header-change]])。**一方 20 插件随主树重编**,无在野旧插件,故无「旧插件走旧路径」风险;但分片仍保 master 恒绿(见 §5)。

## 5. 分片计划

### 5.0 最小务实版分片(本轮实现,见 §0)

- **片1**:`ScopedPluginContext`(每插件代理 ICoreContext,包装 commands/services/eventBus,**记录本插件成功注册项**;imageSources/document/logger/config/navigator 透传)+ 回滚。纯核心 + 假注册表单测:注册若干→回滚只撤本 owner;命令 id 冲突项(register 返回 false)**不记、回滚不动他 owner**(钉死 H2 的 id 冲突安全);服务 iface/事件订阅记录与回滚。
- **片2**:`PluginManager` 接通——每插件传 `ScopedPluginContext`;`create/initialize` try/catch;`initialize()==false` 或抛异常→`ctx.rollback()`+destroy+Error+continue(不再裸 destroy)。E2E 夹具:throwing-init、register-then-fail(注册命令后返回 false)→断言回滚彻底、进程不崩、他插件命令存活。
- **片3**:回调与解码异常边界——`CommandRegistry::trigger`/`EventBus::publish` 最外层 try/catch(隔离抛异常的插件回调,每 handler 单独 catch 不中断其余);`DocumentSession` worker(:152)/sync(:460)/`ImageSourceRegistry::open` try/catch→error/skip;`JANUS_PLUGIN_EXPORT` create 内部 catch→null。测:throwing-command/handler 不 terminate;throwing 源→document.error+m_inFlight 清+不崩。

**本轮不升 ABI 2.3、不加 unregisterSource、不做 drain/pin/服务图**(§0)。下方 §5.1 为全量严格版分片(长线参照)。

### 5.1 全量严格版分片(长线参照,合并防半启用态,发现 H11)

- **片1**:四注册表 owned 事务原语(权威 owner 索引 / tryRegister→token / unregisterByToken / rollbackOwner / priority 预取 / 冲突拒绝 / 通知隔离)+ drain 闸纯核心。**同片自足可测**(§6 全失败窗口 + 顺序不变)。不接 PluginManager、不升 2.3(旧路径仍在,master 绿)。
- **片2**:`ScopedPluginContext`(注入 OwnerHandle + 路由 + lease+catch 回调 + 源/流包装器 + 命令变更监听拒绝)。纯核心 + 假注册表集成测。
- **片3**:`PluginManager` 接通(每插件 context + create/init 异常边界 + rollbackOwner 回滚 + drain 卸载)+ **ABI 2.3 原子切换**(此片同时接通防线并升版,无「2.3 已启用但 owner 防线未接」中间态)。E2E 夹具:throwing-init / register-then-fail / notifier-throws / priority-throws / concurrent-unload。
- **片4**:解码扩展点异常边界(worker/sync/registry::open)。throwing 源 → document.error + m_inFlight 清 + 不崩。

## 6. 测试计划(覆盖决定 H2/H4 成败的失败窗口,发现 §6/M6)

纯核心注入假依赖,**必测**:①命令插入后 registered-listener 抛异常(提交不回滚、通知隔离);②源 push 后 `priority()` 抛(预取缓存,原表顺序不变);③owner A 注册 id→显式注销→B 重注册同 id→A 回滚不误删 B;④服务 iface 冲突拒绝 + 按 token 回滚;⑤command trigger/event handler 抛异常被隔离不 terminate;⑥trigger/publish 在飞时并发 unload(drain 等 activeCallCount 归零);⑦回调内自卸载不死锁(拒绝/延后);⑧stream 跨 unload 存活(pin owner);⑨服务消费者未毁时禁热卸载;⑩代理侧 token 分配失败不致半提交(权威回滚兜底);⑪removal-listener 抛异常;⑫drain 超时保存活标 deferred 不 destroy。
- 夹具插件 .dll 走既有 `janus_add_test_plugin`;图像源用 **`QTemporaryDir` 绝对原生路径**(open 收本地路径、不解析 URL,不用 file://);GUI 系 offscreen 三件套 + `-o 文件,txt`;全量 `ctest -C Release`([[build-test-release-config]] 单构建树禁双 ctest 并发)。

## 7. 风险与安全

- **ABI 2.2→2.3**:owned 注册虚函数 append + IImageSourceRegistry append + IPlugin C 导出;全量 sed + dumpbin 双符号 + 依赖 exe 全量重编。一方插件全量重编,无在野旧插件。
- **owner 权威原子性**:注册+建账同锁;回滚走注册表权威索引非代理 token;通知/priority 异常隔离;冲突拒绝;注销按 token+owner 世代——H2 五不变式,片1 单测钉死。
- **drain 线性化**:tryAcquire/beginClose 同 mutex 线性化;condvar 带 deadline;自卸载检测;超时保存活不 destroy(L2)。源/流全对象图 pin owner。
- **异常必收尾**:catch 覆盖快照复制+dispatch;noexcept C 导出勿让异常穿 `extern "C"`;解码 catch 后必回投清 in-flight([[multipage-session-paging-semantics]])。
- **服务**:消费即 pin provider,逆拓扑关停屏障,禁带消费者热卸载。

## 8. 长线路线图(本设计非目标,第三方生态另立项)

设计门轮2 已给出完整蓝图,留档待立项:①**工具链指纹门**(CMake 生成规范 ABI 描述符哈希,承诺收窄为「只阻断不匹配后 ABI 调用、不可信永进子进程」);②**子进程隔离**(`execution_policy` 宿主计算 effective 值、remote-safe 能力集、异步命令 RPC、崩溃隔离);③**IPC 硬化**(固定 QDataStream 版本/长度上限/帧验证/nonce/request-id·deadline·backpressure/共享内存 TOCTOU-安全快照复制);④信任策略(publisher/签名/管理员 allowlist)。前身文档 `plugin-ecosystem-abi-isolation.md`(v2)存完整设计与两轮门发现。

## 9. 待 Codex 设计门(降范围后)确认
1. owned 注册表权威回滚 + drain 线性化闸 + 源/流全对象图 pin 是否足以证明 H2/H4 in-process 闭合。
2. 服务「消费即永久 pin + 逆拓扑关停」保守策略是否可接受(vs 引入 lease'd service handle)。
3. 命令变更监听器 MVP「拒绝」是否可接受(一方插件不用)。
4. 分片(片1 原语自足、片3 原子切换 2.3)是否各自独立可提交、master 恒绿。
