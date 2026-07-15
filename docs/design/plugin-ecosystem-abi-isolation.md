# 开放插件生态:事务化 owner 注册 · 排空生命周期闸 · ABI 指纹门 · 子进程隔离(设计 v2)

> 规划:F55(插件市场/生态)· 外部架构审查 H2/H4/H6 的正解 | 状态:设计 v2(2gate 阶段 A,已过一轮 Codex 设计门,采纳 16 项发现后重写)
> 前置阅读:`docs/技术架构文档.md` §5.5(进程隔离与子进程沙箱,📋)/ ADR-005;`plugin-sdk/`(IPlugin/CommandRegistry/ServiceLocator/EventBus/PluginMetadata)、`core/include/janus/core/{ICoreContext,IImageSource}.h`
> v1→v2 关键修订:owner 归属从「代理旁路日志」升为**注册表内事务原语**;新增**排空(drain)生命周期闸**治在飞回调 UAF;注册/命令/事件回调**全包异常边界**;指纹门改为**CMake 生成的规范 ABI 描述符**且承诺收窄为「阻断不匹配后的 ABI 调用」而非「阻断加载」;子进程定义**remote-safe 能力集**+异步命令+硬化 IPC;隔离判据改用新 `execution_policy` 而非 `third_party`(依赖清单)。

## 1. 背景与目标

用户决定把 JanusPic 从「插件仅同仓可信、随主树同工具链全量重编」推进为**开放第三方插件生态**。三个结构性问题(外部审查 H2/H4/H6 各命中一角):

- **H6**:兼容门仅比对字符串 `"janus-plugin-2.2"`,却跨传 C++ 虚表/Qt 类型/`std::function`/智能指针。异构工具链第三方 DLL 过门后虚表错位/分配器不匹配/静默堆破坏。
- **H2**:插件 `initialize()` 半途失败,宿主只 `destroy` 不回滚,已注册命令/服务捕获已析构 `this` → 悬空回调 UAF。**简单调 `p->shutdown()` 被证伪不安全**(id 冲突时无条件注销掉前一插件同 id 命令)。
- **H4**:`create/initialize` 及命令/事件回调、解码 worker、`ImageSourceRegistry::open` 无异常边界,抛出即穿透 `main` → `std::terminate`。

**目标**
- ① 地基:**事务化 owner 注册 + 排空生命周期闸 + 全 ABI 调用点异常边界**(彻底修 H2/H4)+ **规范化工具链指纹门**(H6)。ABI `2.2→2.3`。
- ② 隔离:落地 §5.5/ADR-005 的**子进程 `execution_policy` + 硬化 IPC**,不可信第三方 out-of-process、崩溃隔离;可信一方内建插件仍 in-process。

**非目标(明确不做)**
- 不做签名/权限强制沙箱(Job Object/AppContainer)/纯 C 版本化 API/市场后端(第③阶段,另立项)。
- 不改 20 个一方插件源码:归属经**2.3 SDK 模板函数**转调新虚函数实现,插件调用点不变。
- 子进程 MVP **不支持跨进程任意 C++ 服务接口 + 完整 ICoreContext**;仅暴露 remote-safe 能力集(命令注册/图像源),其余能力调用记为硬错误使 initialize 事务失败(不静默返回 null)。
- 不引第三方 IPC/序列化库(Qt `QLocalSocket` + `QSharedMemory` + 固定版本 `QDataStream`)。

## 2. 现状核实(grep 实证,含 v1 被证伪点)

- 加载:`QLibrary` 同进程装载;`activate/unloadAll` 已有 try/catch,`create/initialize` 无(H4)。**指纹在 `QLibrary::load()`(PluginManager.cpp:258)之后才能 resolve `janus_plugin_abi()`(:276)读到——加载期 DllMain/TLS/静态初始化已执行**(故「加载前干净拒载」不可承诺)。
- ABI 门:`kSupportedPluginAbi="janus-plugin-2.2"` 纯字符串等值。
- 注册面**非事务、非归属**:
  - `CommandRegistry`:`registerCommand` **先插入再调可抛监听器**(CommandRegistry.cpp:19/22);`trigger` **复制 std::function 后解锁执行**(:50/52,同步、在飞回调不可撤)。
  - `ServiceLocator`:`registerServiceVoid` 返回 **void**、同 iface **直接覆盖**(ServiceLocator.cpp:10);`unregisterService` **无条件删**(:20)。无「注册成功」概念、无枚举。
  - `EventBus`:`subscribe→SubscriptionId`/`unsubscribe(id)`;**复制订阅快照后调用**(EventBus.cpp:48,在飞不可撤)。
  - `IImageSourceRegistry::registerSource(shared_ptr)` 返回 **void**、**无 unregister**;`open` 循环调插件 `canHandle/open`、`registerSource` 后按 `priority()` **排序时才调插件**(ImageSourceRegistry.cpp:14),`priority()` 可抛。
- `PluginMetadata`:`third_party` 是 **QStringList(依赖清单,convert 填 ["LibRaw"])**——**不是信任来源**;`load_mode(in-process|sub-process)`、`permissions`、`ui_anchors` 存在;`sub-process` 目前报错(📋)。
- `ICoreContext` append-only;暴露 document/imageSources/services/eventBus/commands/logger/config/navigator 全量。

## 3. 方案与取舍

### 3.1 事务化 owner 注册(修 H2)—— 归属下沉进注册表,不做旁路日志

**核心**:归属必须与注册**在同一把锁内原子提交**,并全程可按不可复用的 `RegistrationId` + owner **世代**回滚。为此 2.3 给四个注册表各加**带 owner 的事务方法**(append-only 虚函数);SDK 侧旧模板函数内部转调新方法,插件源码不变。

- `ICommandRegistry`:`RegistrationId tryRegisterCommand(OwnerId, Command)`(冲突返回无效 id,**不插入**);`bool unregisterByToken(OwnerId, RegistrationId)`(仅本 owner 可注销)。注册与「插入+建账+装 owner 世代」同锁提交;**注册后通知逐个 try/catch 隔离,不改提交结果**(修发现①⑧)。
- `IServiceLocator`:`RegistrationResult tryRegisterServiceVoid(OwnerId, iface, svc)→RegistrationId`(**冲突显式拒绝、不覆盖**——修发现⑤);`unregisterByToken(OwnerId, RegistrationId)`。
- `IEventBus`:`subscribe` 已返回 token,补 `subscribeOwned(OwnerId,...)→SubscriptionId` 记 owner;`unsubscribe` 按 owner 世代校验。
- `IImageSourceRegistry`:`RegistrationId registerSourceOwned(OwnerId, shared_ptr)`(**RegistrationId 定标识,shared_ptr 只保活**——修发现⑦);`bool unregisterSource(RegistrationId)`;`priority()` 排序调用点 try/catch 隔离,坏源不进表。

**代理仍在,但只做"路由到带 owner 方法 + 记 token"**;原子性在注册表。所有 register/**unregister**/subscribe/**unsubscribe** 都经代理并**校验 owner 世代**——A 注销后 B 复用同 id,A 回滚不误删 B(修发现⑥)。

- 备选(淘汰):代理旁路日志(v1)——注册后监听器/`priority()` 抛出时账未记、回滚漏掉,H2 未闭(发现①)。给注册加 ownerId 参数——侵入 20 插件调用点。

### 3.2 排空(drain)生命周期闸(修 H2 的在飞 UAF,发现②)

注销只挡新调用,挡不住 `trigger`/`publish` 已复制、正在别的线程执行的回调。每个 owner 加 `{closing, activeCallCount}` 闸:代理包装**命令 trigger / 事件 handler / 图像源 open** 的执行——进入取 execution lease(closing 则拒绝),退出释放。卸载序:**置 closing → 注销所有 token → 自旋/等待 activeCallCount 归零 → 才 destroy 插件**。服务是长缓存裸指针无法 lease:**存在消费者时禁止热卸载**(记消费依赖;强卸载仅在关停期),契约文档明示。

### 3.3 异常边界(修 H4,覆盖回调面,发现⑧)

- 生命周期:`create/initialize/activate/shutdown/deactivate` 全包 try/catch;`initialize` 抛→§3.1 owner 回滚 + destroy + Error + continue;清理里的 shutdown 亦各自隔离。
- **回调面**:代理包装 command trigger / EventBus handler 统一 catch(记 owner 错误、隔离,不 terminate)。
- 导出入口:`janus_plugin_create/destroy/abi` 在**插件 DLL 内部**做成真正不抛的 C 边界(catch 后返回错误码/null),**不依赖异常穿 `extern "C"` 再由宿主 catch**(MSVC `/EH` 模型对 `extern "C"` 展开有特定假设)。
- 解码:worker(DocumentSession.cpp:152)最外层 try/catch→带 error 的 DecodeResult 经 `onFrameReady` 回投(清 m_inFlight+发 document.error,不留卡死 loading);`decodeCurrentFullSync(:460)` 同理;`ImageSourceRegistry::open` 单源捕获跳过。

### 3.4 工具链指纹门(修 H6,含 v1 承诺收窄,发现⑬⑮)

- 指纹用 **CMake 生成的规范 ABI 描述符**(单一版本化结构体哈希),字段至少:`arch`、`编译器前端(MSVC/clang-cl)`、`_MSC_FULL_VER`、`_MSVC_STL_VERSION/_UPDATE`、`CRT 模型(_DLL+_DEBUG+_MT → /MD·/MDd·/MT·/MTd)`、`EH(_CPPUNWIND + CMake 注入的 /EHsc·/EHa)`、`RTTI(_CPPRTTI)`、`/Zp 打包`、`_MSVC_LANG`、`Qt 主.次 + shared/static + debug/release`(Qt patch 号不纳入)。宿主与插件用**同一 CMake 生成头**算指纹,`isCompatibleAbi` 拆版本段(须 2.3)+ 描述符哈希逐字段比,不匹配把差异写 `entry.error`。
- **承诺收窄**:指纹在 `QLibrary::load()` 之后才读——**只能阻断"不匹配后的 C++ ABI 调用",不能阻断加载期 DllMain/静态初始化的崩溃/破坏**。故:**不可信插件永不 in-process 加载,一律进 `plugin-host.exe`**;in-process 仅限一方可信插件(指纹恒匹配,作二次防线)。可选增强(记③阶段):把指纹放 PE 只读资源段离线读、或探针子进程预验。

### 3.5 子进程隔离(落地 §5.5/ADR-005,发现③④⑭)

- **分流判据**:新增 manifest 字段 `execution_policy(in-process|isolated)` 与 `publisher/trust_level`,由安装来源/管理员策略决定;**不复用 `third_party`(依赖清单)**。`isolated` → spawn `plugin-host.exe <id> <ipc-name>`。
- **remote-safe 能力集**:子进程插件**不给完整 ICoreContext**,给一个仅含**命令注册 + 图像源注册 + 受限 config/logger 读**的 remote SDK;`document()/eventBus()/services()->get()/navigator()` 等**不支持,调用即由子进程侧代理记为硬错误,使 initialize 事务失败并报清晰原因**(不静默 null)。manifest 声明所需能力,启动前预检。
- **命令语义:异步**——`trigger` 只表「已受理」,结果走事件/future;避免父主线程同步等子进程、子进程又回调需主线程处理导致**死锁**(不用嵌套 GUI event loop)。同步 in-process 与异步 sub-process 语义差异在文档与 SDK 明示。
- 崩溃隔离:子进程退出/管道断→父 `PluginIPCProxy` 标 Error、发 `plugin.crashed`,父不崩。

### 3.6 IPC 硬化(不可信输入护栏,发现⑯)

`QLocalSocket` 控制 + `QSharedMemory` 帧。协议:固定 `QDataStream` 版本+字节序;**每类消息最大长度上限**;**图像帧验证 width/height/stride/format + 乘法溢出**;启动**随机 nonce 握手**;每请求 `request-id + deadline + 取消 + backpressure`;共享内存**状态机(写完→提交→父复制/消费→ACK→释放)**并测 crash 各阶段回收(随机 pipe/segment 名,硬超时,同名重启清理)。恶意/损坏子进程无法靠超大 length/负尺寸/stride 溢出/截断/不响应令父 OOM/越界/卡死。

## 4. 关键接口 / 类边界

**可测纯核心(离线单测)**
- 四注册表的**事务原语**(tryRegister→token / unregisterByToken / owner 世代)+ **drain 闸**(closing/activeCallCount)——注入假回调,钉死 H2/H4 全失败窗口。
- `AbiDescriptor`(CMake 生成 + 兼容判定纯函数)——字段匹配/不匹配矩阵。
- `IpcCodec`(消息编解码 + 长度/溢出/版本护栏,纯 buffer 往返)。

**宿主胶水(集成/E2E)**
- `ScopedPluginContext`(路由到带 owner 方法 + 记 token + lease 包装回调)。
- `PluginManager` loadAll:指纹门 + 异常边界 + owner 回滚 + drain 卸载 + in/isolated 分流。
- `plugin-host.exe` + remote SDK + `PluginIPCProxy`(父)/`HostSideContext`(子,能力预检)。

**ABI 变更(2.2→2.3,append-only,全量重编)**
- `ICommandRegistry`/`IServiceLocator`/`IEventBus`/`IImageSourceRegistry` 各追加带 owner 的 tryRegister/unregisterByToken(+ ImageSource unregisterSource)。**append-only 仅在 2.3 精确拒绝全部旧插件 + 宿主全量重编时安全**(旧 vtable 本身不兼容,靠指纹门挡)。`IPlugin.h` 指纹宏 + noexcept C 导出;`ICoreContext` 不加虚(代理与 remote SDK 是新类)。

## 5. 分片计划(重排,每片末尾无「半启用」可发布态;发现⑨⑩)

**① 地基**
- **片1**:四注册表事务原语(tryRegister→token/unregisterByToken/owner 世代/注册后通知隔离)+ **完整 2.3 指纹门**(AbiDescriptor + isCompatibleAbi)。**同片落地防「2.3 已接受但 H6 未启用」中间态**。测:见 §6 失败窗口全集 + 指纹匹配矩阵。
- **片2**:`ScopedPluginContext` 四面代理(路由+记 token+lease 包装 trigger/handler/open)+ drain 闸纯核心。
- **片3**:`PluginManager` 生命周期接线——异常边界(create/init/activate/shutdown)+ owner 回滚 + drain 卸载 + 指纹门分流拒载。测:throwing-init/register-then-fail/notifier-throws/priority-throws/bad-fingerprint 夹具。
- **片4**:解码扩展点异常边界(worker/sync/registry::open)。测:throwing 源 → document.error + m_inFlight 清 + 不崩。

**② 隔离**(片5 起,前置于任何 isolated/第三方插件)
- **片5**:IPC 协议/`IpcCodec` 纯核心(版本/长度/溢出护栏)+ `QLocalSocket` 往返 + 子进程**监督器**(spawn/存活/崩溃检测)。
- **片6**:生命周期 RPC(initialize/activate/shutdown 跨进程)+ **能力预检 + 服务/不支持能力硬错误拒载**。
- **片7**:生产 `loadAll` 分流(`execution_policy=isolated` → 子进程),**feature flag 灰度**;一方插件仍 in-process 全量回归。
- **片8**:命令跨进程(元数据注册 + 异步 trigger RPC)E2E。
- **片9**:图像源控制面(canHandle/open RPC)E2E。
- **片10**:共享内存帧回传(状态机 + crash 各阶段回收)E2E。

## 6. 测试计划(覆盖决定 H2/H4 成败的失败窗口;发现⑪⑫)

纯核心注入假依赖,**必测**:①命令插入后 registered-listener 抛异常;②源 push 后 `priority()` 抛异常;③owner A 注册 id→显式注销→owner B 重注册同 id→A 回滚不误删 B;④服务 iface 冲突拒绝 + 按 token 回滚;⑤command trigger/EventBus handler 抛异常被隔离不 terminate;⑥trigger/publish 在飞时并发 unload(drain 闸等归零);⑦服务消费者缓存裸指针时禁热卸载;⑧命令 id 冲突不入 owned(必要但**非充分**证明,须与上述合看)。
- 夹具插件 .dll 走既有 `janus_add_test_plugin`;新增 throwing-init/register-then-fail/notifier-throws/priority-throws/bad-fingerprint/service-in-isolated(拒载)六个。
- 图像源用 **`QTemporaryDir` 绝对原生路径**(open 直收本地路径、`QFile`,**不解析 URL**——不用 file://);子进程 E2E 用 `QProcess` 起真 `plugin-host.exe`,随机 pipe/segment 名 + 硬超时 + crash 清理 + 同名重启。
- 全量 `ctest -C Release`(改导出头须全量重建,[[stale-exe-abi-after-header-change]] [[build-test-release-config]])。

## 7. 风险与安全

- **ABI 2.2→2.3**:四注册表 append 带 owner 虚函数 + IPlugin 指纹;全量 sed 升版 + dumpbin 验双符号 + 依赖 exe 全量重编([[exported-fn-signature-abi]])。旧 2.2 插件被指纹门干净拒(在 in-process 二次防线;不可信本就进子进程)。
- **owner 原子性**:注册+建账同锁;注册后通知异常隔离不改提交;id 冲突不入 owned;注销按 token+owner 世代——四条是 H2 不变式,片1 单测钉死。
- **drain 不留 UAF**:卸载 closing→注销→等 activeCallCount 归零→destroy;服务禁带消费者热卸载。
- **异常边界必收尾**:catch 后必回投清 in-flight([[multipage-session-paging-semantics]]);noexcept C 导出勿让异常穿 `extern "C"`。
- **指纹承诺**:只阻断 ABI 调用非加载;不可信插件永进子进程;文档/UI 明示「子进程=崩溃隔离,非安全沙箱;permissions 目前仅描述字段未强制」,不给「已安全」错觉。
- **IPC**:版本/长度/溢出/超时/nonce/backpressure/共享内存状态机全覆盖,防 OOM/越界/卡死。
- **子进程能力缺口**:不支持能力/服务型子进程插件**硬错误拒载 + 清晰引导**,不静默降级。

## 8. 待 Codex 设计门(第 2 轮)确认
1. 四注册表加带 owner 事务虚函数 + drain 闸 的 ABI/复杂度是否可接受(vs 更激进的注册表重写)。
2. 指纹改「CMake 生成规范描述符哈希」+ 承诺收窄为「阻断 ABI 调用非加载、不可信永进子进程」是否认可。
3. 子进程 remote-safe 能力集 + 异步命令 + 不支持能力硬错误 的边界是否合理。
4. 分片重排(地基4片先原语+指纹同片、隔离6片按协议→生命周期→分流→命令→图像→帧)是否各自独立可提交。
