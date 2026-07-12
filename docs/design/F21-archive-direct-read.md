# F21 压缩包直读(ZIP/RAR/7z)实现设计(规划 P44,P0)

> 状态:定稿(阶段 A,已纳入 Codex 设计审三轮,三审判「修清自然序命名即可进入
> 实现」——已修,见 §2.2b 两阶段命名)。对标 Honeyview 招牌免费
> 功能、漫画党刚需(差距文档第 139 行、痛点表第 260 行 ⭐⭐)。落地库:已 vendored
> 的 **libarchive 3.8.5**(`3rdparty/LibArchive`,DLL 版)。
>
> v2 修订(相对 v1,纳一审):① 引入逻辑条目模型与 `ArchiveSession` 引用计数(修
> 快照悬空);② 落盘改**扁平索引安全命名**,内部路径永不用于写盘(zip-slip 结构性
> 消除 + Windows 命名安全);③ 补文件名编码策略、进程级磁盘预算、逐块取消、加密
> 状态机、多实例清理、片2拆分。
> v3 修订(纳二审):抽取改**统一单趟融合 `extractAll`**(消除 list/materialize 分离致
> solid 双解压的矛盾),首页于抽取完成时打开、**复用既有 `kDirectoryScanCompleted`
> 异步扫描契约不新增事件**(接入面最小);ZIP 秒开首图降级为后续增强。
> v3 定稿(纳三审):落盘改**两阶段命名**(§2.2b)——阶段1 物理序唯一名 `_raw_N`
> 抽取(自然序抽取时未知),阶段2 完成后按自然序重命名为逻辑索引名,显示/排序一致;
> 补 `Cancelled` 状态、`onEntryReady` 仅进度不发布导航条目。

---

## 1. 背景与目标

### 1.1 现状(已核实)
- **F21 未实现**:全仓无 archive/解压代码。`DualPageWindow` 漫画阅读器已在,但消费
  的是磁盘上已解压的图片序列——「压缩包不解压直接看」是独立缺口。
- **libarchive 已就位未接入**:`3rdparty/LibArchive/{include,lib,bin}`,archive.dll 3.8.5,
  CMake 零引用。已 dumpbin 实证:导出 read 格式 `zip/zip_seekable/rar/rar5/7zip`、
  write API(`archive_write_set_format_zip/_7zip`,测试可现生成 zip/7z)、
  `archive_read_add_passphrase`/`archive_read_has_encrypted_entries`。运行时依赖闭包
  (`dumpbin /dependents archive.dll` 权威,Codex 片0/1 复核纠正):`archive.dll +
  zlib1.dll + bz2.dll + liblzma.dll + lz4.dll + zstd.dll + **libcrypto-3-x64.dll**`
  ——archive.dll **直接导入** `libcrypto-3-x64.dll`(`OPENSSL_cleanse`),是**加载期硬
  依赖**(非仅 AES 加密),缺则 archive.dll 无法加载、连累 janus-core/app 启动失败;
  必入闭包(libssl 非依赖,不入;XmlLite/ole32 为 Windows 系统库)。
- **消费主链**(Explore 实证):`MainWindow::openPath(path)`(`ui/src/MainWindow.cpp:2032`)
  同时驱动 `navigator->setCurrent(path)` 与 `document->open(path)`;目录 seed 走异步
  `onDirectoryScanCompleted → openCurrent`(3807→3825);翻页 `onNavNext/Prev/First/Last
  → openCurrent`(2140-2156)从 `nav->currentPath()` 取路径交 `doc->open`。放映/对比/
  双页/批处理/转换/PDF/拼图诸插件在启动瞬间**快照 `nav->entries()` 并长期持有**。
- **真实 fs 硬点仅 6 处**:`ImageSourceRegistry::open`(QFile 读 64B 魔数)、各
  `IImageSource`(QImageReader/QFileInfo.suffix)、`DocumentSession::statStamp`
  (QFileInfo exists/mtime/size 新鲜度双取 + 负缓存)、`DirectoryNavigator::scanDirectory`
  (QDir)、EXIF `loadExif`(QFile)、UI 散点(取名/文件操作)。**只要下游拿到真实临时
  文件路径,这 6 处零改动。**

### 1.2 目标(v1)
1. 打开 `.zip/.cbz/.rar/.cbr/.7z/.cb7`(拖入/菜单/双击关联/命令行/最近文件)→ 无需
   手动解压,像浏览文件夹一样翻阅其中图片,复用全部既有解码/缩略图/双页/放映/对比/
   EXIF/降采样/新鲜度能力,下游**零改动**。
2. 翻页在压缩包图片条目间环绕,顺序 = 压缩包内条目名的**自然名序**(权威逻辑序,
   非物理落盘序)。
3. 大档不冻结 UI:抽取在后台线程,主线程不卡;首页于抽取完成后打开(典型漫画档
   数百张小图,亚秒~数秒),抽取期间显示进度(复用 `isScanning()` UI)。
4. 安全:抗 zip-slip、抗解压炸弹、抗磁盘写满、跳过链接/设备条目、加密档与坏档优雅
   报错不崩;中文文件名(GBK/UTF-8 混杂)正确显示与落盘。

### 1.3 非目标(v1,列后续独立片)
- **压缩包内编辑/回写**:archive 只读;查看时破坏性文件操作(删/改名/移动/覆盖存)
  在 archive 派生路径上**禁用**(§6.4)。导出/另存到压缩包外保留。
- **加密档密码输入 UI**:加密 → 明确报错。密码流独立片。
- **嵌套压缩包**、**写/创建压缩包**、**tar/gz 家族**、**渐进翻页**(抽取未完时
  entries 为空、显示进度,完成才可翻)、**ZIP 秒开首页**(中央目录预列 + seekable
  先抽自然序首页的早发布优化,列后续增强——v1 统一走单趟融合、完成即开首页,见
  §2.2c)、**文件浏览器把压缩包当图库缩略**、**文件夹扫描把压缩包并入图片序列**
  (不做图库套图库)。
- **内存流式解码**(不落盘直接从字节解):见 §2.1 候选 B 淘汰。

---

## 2. 方案与取舍

### 2.1 三候选与取舍
**候选 A(推荐):逻辑条目源抽象 + 顺序抽取到会话临时文件,下游拿真实临时路径。**
`DirectoryNavigator` 内部引入条目源策略 `IEntrySource`,两实现:`FileSystemEntrySource`
(包装现有 `QDir` 行为,语义 100% 保留)、`ArchiveEntrySource`(libarchive 枚举+抽取)。
下游 6 处真实 fs 硬点全部作用于真实临时文件、零改动。

**候选 B(淘汰):纯虚拟路径 + 逐源 from-bytes 解码。** 击穿 ABI 冻结的 `IImageSource`
(尾插虚函数,外部源插件不兼容,须 bump 插件 ABI)、击穿 `DocumentSession::statStamp`
新鲜度/负缓存、击穿所有 `QFileInfo(path)` 取名/判存/文件操作散点;逐源 from-bytes
风险 = 源数 × 每源坑。收益(省临时磁盘)不抵风险。

**候选 C(淘汰):MainWindow 直抽到临时目录、navigator 不改、按普通目录扫描。**
navigator 单目录扫描 + 文件名排序丢弃压缩包权威序、跨子目录同名碰撞、临时目录无归属。
候选 A 用「archive 权威逻辑列表」而非「重扫临时目录」根治。

### 2.2 推荐候选 A 的关键决策

**(a) 逻辑条目 vs 物化临时文件分离(修 Codex 高:条目身份)。**
枚举得到的是**逻辑条目**(稳定 ID + 解码显示名 + 排序键 + 声明大小),与「是否已物化
成临时文件」正交。排序/定位/刷新全部按逻辑条目,不依赖临时路径。见 §3.1 模型。

**(b) 落盘:两阶段命名——物理序唯一名抽取,完成后按自然序重命名(修 Codex 高
5b/5c/zip-slip + 三审:自然序抽取时未知)。** 自然名序须抽完全部条目才能确定,故落盘
分两阶段:
- **阶段1(单趟抽取时)**:每图片条目写**物理序唯一临时名**
  `<会话临时根>/_raw_<物理序号>.<ext>`——抽取时即定、不依赖尚未知的自然序。
- **阶段2(单趟完成后,由 ArchiveEntrySource)**:按逻辑 `displayPath` 自然名序排序、
  分配逻辑索引,**同目录内重命名**为 `<5位零填充逻辑索引>_<安全化基名>.<ext>`;重命名
  非解压、O(N) 廉价、同盘同目录原子安全。`ArchiveEntry.tempFilePath` 与 navigator
  `Entry.path/fileName` 取重命名后的最终名。

**压缩包内部 pathname 只进逻辑元数据(`displayPath`/排序/扩展名判定),两阶段均不参与
构造写盘路径**——于是:
- **zip-slip 结构性不可能**:写盘目标恒为受控名(`_raw_N` 或逻辑索引名)、恒在临时根内,
  `..\`、`C:foo`、`\\?\`、UNC 等一律无从生效。
- **Windows 命名安全**:`CON/AUX`、尾点尾空格、`<>:"/\|?*`、控制字符、超长组件、
  大小写/Unicode 归一化碰撞——全部因「不用内部名落盘 + 序号保唯一」而规避。
- 安全化基名仅为可读性(取解码基名,截断 + 非法字符替换 + 空则省略);扩展名取**解码后**
  逻辑名的后缀(供 registry `suffix()` 路由),非法/缺失则由魔数兜底或标记跳过。
- **显示/排序一致**:navigator `Entry.fileName` = 重命名后基名(含逻辑索引前缀),名序
  排序 = 逻辑索引序 = 自然序;`QFileInfo(tempPath).fileName()` 对标题/缩略图**顺序与
  显示一致**;mtime/size 排序取 `ArchiveEntry` 逻辑元数据(§3.2);更友好的「压缩包名 —
  原条目名」由 §3.3 探针 + 逻辑 `displayPath` 提供。

**(c) 统一单趟融合抽取,完成即开首页(修 Codex 高 1a + 二审:list/materialize 分离
致 solid 双解压)。** libarchive 单趟流式,物理序 ≠ 自然名序。v1 决策:**所有格式走
同一条单趟融合路径**——一次 `archive_read` 打开,逐条 `archive_read_next_header` →
判类型/加密 → 图片则 `archive_read_data_block` 循环写扁平安全名临时文件(逐块查
取消/预算/写错)、非图 `archive_read_data_skip`;**solid 只解压一遍**。抽完得**物理序**
条目集,再按自然名序排序、分配显示顺序、打开首页。
- 取舍:**不区分 list()/materialize() 两阶段**(避免 solid 枚举与抽取各解压一遍),
  故抽取未完时条目列表未知——`entries()` 抽取期为空、显示进度,完成才全量可翻。
- 「ZIP 中央目录预列 + seekable 先抽自然序首页」的秒开优化确实可行(zip 读头不解压
  数据),但它是**叠加在单趟之上的可选增强**、非 v1 必需(§1.3 非目标),不改变
  单趟融合的基线契约。典型漫画档单趟亚秒~数秒完成,完成即开首页已满足 P0。

**(d) 抽取线程复用 navigator 后台池 + 代际软取消**,但取消/预算/写错**每个 data block
检查**(修 Codex 中 1c),不等整条目结束。见 §3.1/§6.2。

**(e) RAR 许可**:libarchive 3.8.5 的 RAR/RAR5 读是其自研 BSD 实现(非 unrar 源码),
规避 unrar 许可问题。已知限制:加密 RAR、个别老 RAR3 压缩方法不支持 → 优雅报错。

### 2.3 异步事件契约:复用既有目录扫描契约(修 Codex 高 1b、中 3b;二审后简化)
单趟融合(§2.2c)使抽取 = 一次后台「扫描」,**直接复用现有目录 seed 异步契约,不新增
事件**——MainWindow 对 archive 与目录 seed 走**同一条** `onDirectoryScanCompleted →
openCurrent` 路径(`MainWindow.cpp:3807→3825`),接入面最小。

| 阶段 | 事件 | isScanning() | entries() | 语义 |
|---|---|---|---|---|
| setCurrent(archive) 受理 | — | true | 空 | 后台单趟抽取起;`openPath` 经 `isArchiveContext()` 分流,**不** eager `doc->open` |
| 抽取完成 | `kDirectoryScanCompleted`(复用;payload 加 `archive`(bool)/`archiveStatus`(int,镜像 `ArchiveOpenStatus`)/`archiveDisplayName`) | false | 全量自然序 | `archiveStatus==Ok` → `openCurrent` 开首页;**多图动作此刻起放行**;next/prev walk 全量 |
| 错误终止 | `kDirectoryScanCompleted`(`archiveStatus`≠Ok) | false | 空/已抽部分 | MainWindow 据 `archiveStatus` 报 Encrypted/Corrupt/NoImages/DiskFull 文案(实现取舍:错误随完成事件的状态字段呈现,不发独立 `kDocumentError`——避免额外事件源;E2E 已验) |

- **字段命名(片2复审中4)**:载荷键定为 `archiveStatus`(整数,镜像
  `core/src/ArchiveExtractor.h` 的 `ArchiveOpenStatus`),navigator 发布侧与 MainWindow
  消费侧一致(非设计初稿的 `status`)。
- **多图快照型入口在完成前一律延后/降级**(沿用现有「扫描窗口 entries 空/单条」契约,
  记忆 async-scan-ui-contract),避免快照到残缺序列。
- 抽取未完 `entries()` 为空、UI 显示进度、不可翻;完成后一次性全量可翻——序列一致、
  索引不漂移。**渐进翻页 / ZIP 秒开首图列后续增强。**

---

## 3. 关键接口 / 类边界

### 3.1 可测纯核心(进 core,不碰 UI;TDD 主战场)

**逻辑条目模型 + `ArchiveExtractor`(新增 `core/src/ArchiveExtractor.{h,cpp}`)**
```cpp
namespace janus::core {

enum class EntryState { Listed, Materialized, Failed };

// 逻辑条目:枚举即得,与物化解耦(修 Codex 高:稳定身份)。
struct ArchiveEntry {
    int      id            = -1;   // 稳定 ID = 自然序索引(refresh/保位锚点)
    QString  displayPath;         // 解码后压缩包内相对路径(显示/排序,§6.7 编码)
    QString  sortKey;             // 自然排序键(= displayPath;QCollator numeric)
    QString  suffix;              // 解码名后缀(registry 路由 + 图片判定)
    quint64  declaredSize = 0;    // 声明解压大小(可 0/谎报,以实际写入兜底)
    quint64  actualSize   = 0;    // 实际写盘字节
    QString  tempFilePath;        // 物化后真实绝对路径(未物化为空)
    EntryState state      = EntryState::Listed;
};

enum class ArchiveOpenStatus {
    Ok, Cancelled, NotAnArchive, Encrypted, Corrupt, Empty, NoImages,
    BudgetExceeded, DiskFull, IoError
};
// Cancelled = 代际软取消致提前返回,非错误——不发 kDocumentError,只丢弃在飞结果
// (§6.5)。其余非 Ok 值经 kDocumentError 呈现对应文案(§2.3)。

// 抽取预算(修 Codex 中/高:全局+输入侧+时间;单会话上限不等于进程安全)。
struct ArchiveBudget {
    quint64 maxEntryBytes    = 512ull<<20;       // 单条解压上限(实际写入侧计)
    quint64 maxSessionBytes  = 2ull<<30;         // 单会话解压总量
    quint64 maxInputBytes    = 8ull<<30;         // 消费的压缩输入总量(solid 前置数据无界防护)
    int     maxEntryCount    = 20000;            // **全部**条目数(非仅图片)
    int     maxElapsedMs     = 120000;           // 抽取墙钟上限
    quint64 minFreeDiskBytes = 1ull<<30;         // 落盘前可用空间安全余量
};

// 测试缝(修 Codex 中 4d/4e):可注入的读输入与写 sink,令测试在第 N 个
// data block 推进代际(验逐块取消)、令第 N 次 write 失败(验 DiskFull/半档不发布)。
struct ExtractHooks {
    std::function<bool()>              shouldCancel;         // 每 data block 查(逐块软取消)
    std::function<void(const ArchiveEntry&)> onEntryReady;  // 每条物化即回调(进度上报)
    std::function<bool(qint64 written)> writeSink;           // 可注入写失败(测试);默认落盘
};

class ArchiveExtractor {
public:
    static bool        looksLikeArchive(const QString& path);   // 扩展名 + 魔数,不解压
    static QStringList archiveExtensions();                     // {zip,cbz,rar,cbr,7z,cb7}

    ArchiveExtractor(QStringList imageExts, ArchiveBudget budget);

    // 单趟融合(修 Codex 二审:list/materialize 分离致 solid 双解压)。一次
    // archive_read 打开,逐条 next_header → 判 filetype(仅 AE_IFREG,跳
    // 目录/符号/硬链接/设备/FIFO)/加密 → 图片则 data_block 循环写**物理序唯一名**
    // `_raw_<物理序号>.<ext>`(逐块查 hooks.shouldCancel / 预算 / 写错,§6.2/§6.6)、
    // 非图 data_skip;solid 只解压一遍。每物化一条经 hooks.onEntryReady 回投(仅进度,
    // 不发布导航条目)。outEntries 为**物理序**结果;自然序排序 + 逻辑索引分配 + 安全名
    // 重命名(§2.2b 阶段2)由 ArchiveEntrySource 在本调用返回后承担。声明大小取
    // archive_entry_size(size_is_set 才可信),实际以逐块累计写入为准。
    ArchiveOpenStatus extractAll(const QString& archivePath, const QString& destDir,
                                 const ExtractHooks& hooks, QVector<ArchiveEntry>& outEntries);
};
}  // namespace janus::core
```
安全语义全部落在 `extractAll` + 完成后重命名(§6):跳过目录/符号/硬链接/设备/FIFO 条目;
加密状态机(§6.3);预算逐块兜底(§6.2);内部名只进 `displayPath`、落盘用扁平索引名
(§2.2b);文件名编码(§6.7)。

**`ArchiveSession`(会话所有权 + lease,修 Codex 高 2a 快照悬空)**
```cpp
// 持 QTemporaryDir + 该压缩包的逻辑条目模型;shared_ptr 引用计数存活。
class ArchiveSession { /* tempDir、QVector<ArchiveEntry>、archivePath、instanceLock */ };

// CoreContext 持有;进程级磁盘预算 + 并发会话上限 + LRU 逐空闲会话(修 Codex 高 5d)。
class ArchiveSessionManager {
    std::shared_ptr<ArchiveSession> open(const QString& archivePath);  // 起会话
    void   trimIdle();                    // 超总预算/并发上限时逐无 lease 的最旧会话
    static bool isArchiveDerivedPath(const QString& path);  // 路径级护栏(修 Codex 中 2d)
};
```
- navigator 持活跃会话的 `shared_ptr`;多图消费方(放映/对比/双页)从 archive 上下文
  启动时,MainWindow 把不透明 lease(`archiveSessionHandle()` 的 `shared_ptr<void>`)
  存入 `m_derivedArchiveLeases`(键=窗口,destroyed 移除)→ 会话存活至该窗口关闭,
  **快照临时路径不悬空**(片3复审高3落地)。
- **v1 实现取舍**:未落地独立 `ArchiveSessionManager`/`isArchiveDerivedPath`;破坏性
  护栏用 `nav->isArchiveContext()`(与正在看的文档同步)判定,覆盖 kDocumentOpened
  与页级 kDocumentError 两处启用点(片3复审高4);切回普通图自然恢复。进程级
  会话管理器/路径级护栏列后续(§6.5)。

### 3.2 导航器接口边界(规划所指「导航器接口要动」)
- **`IDirectoryNavigator` 公共 ABI 仅 append-only 加探针**;`setCurrent/next/.../entries`
  语义原样,archive 模式下 `entries()` 值为临时路径、排序键取逻辑元数据:
```cpp
    // --- appended (F21,ABI append-only) ---
    virtual bool    isArchiveContext() const = 0;
    virtual QString archiveDisplayName() const = 0;   // 压缩包文件名(标题)
    virtual std::shared_ptr<void> archiveSessionHandle() const = 0;  // 交多图窗口持 lease(不透明句柄)
```
  **ABI 说明(修 Codex 中 2f)**:`IDirectoryNavigator` 为 core 内部接口,**无第三方
  实现者**(插件只消费不实现);append-only 探针在「全构建树重编」质量门下安全;core
  与 ui 同版打包、不支持独立替换单个 DLL(同既往所有 core ABI 尾插先例)。
- **`DirectoryNavigator`(dll 私有具体类)内部重构**:抽 `IEntrySource`;archive 模式
  用 `ArchiveEntrySource` 驱动 `ArchiveExtractor` 后台物化;`applyView` 的排序键在
  archive 模式取 `ArchiveEntry.sortKey/declaredSize`(**非临时文件 stat**,修 Codex 高 2c
  跨目录序/mtime 失真);`m_entries` 投影语义不变。
- **`refresh()` archive 语义(修 Codex 中 2e)**:压缩包内容会话内不变 → refresh =
  **在既有逻辑条目上重建过滤/排序视图、按稳定 ID 保位**,**不重抽取、不释放临时目录**;
  同步返回(与现有 refresh 同步契约一致)。「压缩包文件本身在磁盘被改」→ v1 需重开
  (非 refresh 职责)。

### 3.3 UI 胶水(不进可测核心)
- `MainWindow::openPath`(2032):`ArchiveExtractor::looksLikeArchive(path)` 真 → 按
  「archive seed」处理(只 `nav->setCurrent(path)`,**不**立即 `doc->open`;由既有
  `kDirectoryScanCompleted → openCurrent`(`MainWindow.cpp:3807`)开首页);假 → 原逻辑。
- 打开对话框过滤器 / DnD 接受 / `app/src/main.cpp` CLI 收集:并入 archive 扩展名
  (**独立于** `IImageSource::supportedExtensions()`——不得混入,否则文件夹扫描把压缩包
  当图片、registry.open 必失败,记忆 imagesource-registry-fallback-bypasses-guards)。
- 标题栏:archive 模式 `Comic.cbz — 原条目名`(探针 + 逻辑显示名)。
- 破坏性文件操作:`ArchiveSessionManager::isArchiveDerivedPath(doc->currentPath())` 真 →
  灰置删除/改名/移动/覆盖存;批处理等插件若对 archive 派生输入含删/改/移选项须同护栏
  (修 Codex 中 2d)。

---

## 4. 分片计划(每片可独立提交)

| 片 | 范围 | 交付/门 | 测试缝 |
|---|---|---|---|
| **片0 · 构建接入** | `JanusThirdParty.cmake` 找库 + `janus::libarchive` SHARED IMPORTED + `JANUS_HAS_LIBARCHIVE`;core 链接 + POST_BUILD 拷贝 DLL 闭包(**zlib1.dll 单源,见下**);tests PATH 注入 | 编译期能力认领,无产品行为;冒烟测试 libarchive 开 fixture zip 读一条;硬门 `JANUS_REQUIRE_ARCHIVE=1` 防静默禁用 | 配置期缺闭包→功能编译掉(OFF,同 libheif);**部署期缺 DLL=硬加载失败**,归安装完整性测试非降级(修 Codex 中 3c) |
| **片1 · 纯核心** | `ArchiveExtractor`(单趟 `extractAll` + 完成后自然序重命名)+ 全安全护栏 + 文件名编码 + 逐块取消/预算 + 加密状态机 | 纯逻辑全离线 TDD | 测试内 libarchive write **现生成 zip 与基础 7z**;入库 solid-7z/RAR3/RAR5 真实 fixture(带来源可追溯);Windows 文件名边界矩阵(§5);注入 writeSink/shouldCancel |
| **片2a · 条目源重构** | 抽 `IEntrySource`,`FileSystemEntrySource` 行为**完全等价**,无 archive | 全量目录导航回归绿(隔离,证明无回归,修 Codex 中 3a) | 既有 `DirectoryNavigatorTest` 全绿不改断言 |
| **片2b · archive 条目源** | `ArchiveEntrySource`(驱动单趟 `extractAll`)+ `ArchiveSession(Manager)` + 复用 `kDirectoryScanCompleted` + 错误契约(`kDocumentError` 载 status)+ refresh 语义 + 排序键取逻辑元数据 | archive 导航可测;错误契约定案供片3依赖(修 Codex 中 3b) | 注入 `ScanExecutor` 定序 + block hook 验逐块取消;fixture archive 断言完成后全量、next/prev、析构/LRU 清临时、保位 |
| **片3 · UI 接通 + E2E** | `openPath` 分流;扩展名并入 open/DnD/CLI;标题;lease 传递给多图窗口;破坏性操作路径级护栏 | 端到端可用 | offscreen E2E:`Q_INVOKABLE openPath(fixture.cbz)` → 首图 → `onNavNext` → 加密/坏档报错不崩;护栏用例断言 archive 派生路径删除/改名禁用;快照 lease 存活用例 |

依赖:片0→片1→片2a→片2b→片3。**zlib1.dll 单源(修 Codex 高 5e)**:LibRaw 已从
`libraw/bin` 部署 `zlib1.dll`;片0 须先校验 `LibArchive/bin/zlib1.dll` 与其 hash/导出/ABI
——同则复用既有单一部署源、**不新增第二条 POST_BUILD 拷贝命令**(避免 jpeg62 式
「谁后重链谁赢/并行竞写 MSB3073」),异则按 jpeg62 定案择一唯一来源。

---

## 5. 测试计划(离线化缝 + 矩阵)

- **生成 vs 入库(修 Codex 中 4a/4b)**:ZIP 与**基础 7z** 测试内经 libarchive write API
  现生成(确定、无二进制入库);**入库最小真实 fixture** 覆盖 writer 未必产出的组合——
  `solid.7z`、`rar3.rar`(或 `.cbr`)、`rar5.rar`,各注明**生成工具/版本/命令/内容自有或
  许可**(`tests/fixtures/archive/README.md`),仿 heif/jxl fixture 目录范式
  (`JANUS_TEST_FIXTURES` 宏传目录)。
- **Windows 文件名边界矩阵(修 Codex 高 4c,中文漫画主兼容风险)**:GBK-flagged zip、
  UTF-8-flagged zip、无 UTF-8 flag、同包混合编码、`CON.jpg`/`AUX`、尾点/尾空格、
  `a?.jpg` 等非法字符、大小写碰撞(`A.jpg`/`a.jpg`)、重复同路径条目、超长层级(>MAX_PATH)、
  非 BMP 字符。断言:图片按解码名正确判扩展名、落盘成功(扁平索引名)、显示名合理。
- **安全/健壮用例**:zip-slip(`../../x`、`..\x`、`C:\x`——断言恒落临时根内)、解压炸弹
  (声明大小谎报/高比率/万条目→各预算命中)、加密档(`Encrypted` 不崩)、坏档/截断
  (`Corrupt`,已抽部分可看)、非压缩包/空档/无图档、磁盘满(注入 writeSink 第 N 写失败
  →`DiskFull`+半档不发布,修 Codex 中 4e)、逐块取消(block hook 第 N 块推进代际→停写、
  无条目发布、临时安全释放,修 Codex 中 4d)。
- **导航器 archive 模式**:注入 `setScanExecutorForTest` + block hook 定时序,不赌 sleep
  (既有 `HeldExecutor`/`AsyncNavHarness` 范式);断言抽取期 entries 为空、完成后一次性
  全量(非增量发布)、next/prev 环绕、
  排序按逻辑名、refresh 保位、析构/LRU 清临时、`isArchiveContext`。
- **UI E2E**:`QT_QPA_PLATFORM=offscreen`,`Q_INVOKABLE openPath(fixture.cbz)`,`QTRY_*`
  泵事件等首图/翻页/错误;lease 存活用例(archive 起放映后主窗切目录,断言放映路径不悬空)。
- **手动跑 GUI 系 test exe** 三件套(PATH+Qt bin+`LibArchive/bin`、offscreen、
  `QT_PLUGIN_PATH`);优先 `ctest -R`;门控库测试按 heif 先例 `ENVIRONMENT_MODIFICATION`
  注入 `LibArchive/bin` 到 PATH(记忆 manual-qtest-exe-env)。
- **质量门**:片间/收尾**全量 `cmake --build` + 全量 `ctest -C Release`**(build/vs-x64-opencv);
  改导出头(IDirectoryNavigator append)= ABI 变更,依赖 exe 全须重编(记忆
  stale-exe-abi-after-header-change);同构建树不并发双 ctest(记忆 build-test-release-config)。

---

## 6. 风险与安全

### 6.1 路径穿越(zip-slip)—— 结构性消除
**内部 pathname 永不用于构造写盘路径**(§2.2b):落盘恒为 `<临时根>/<索引>_<安全基名>.<ext>`,
恒在临时根内。`..`/`..\`/绝对路径/`C:foo`/`\\?\`/UNC 全部无从生效。displayPath 仅作
显示/排序元数据(仍做显示级 sanitize,纯为可读,不涉安全)。

### 6.2 解压炸弹 / 无界输入 —— 高
`ArchiveBudget` 多维限额,**逐 data block 兜底**(修 Codex 中 1c/1d):单条实际写入超
`maxEntryBytes`、会话总写超 `maxSessionBytes`、**消费压缩输入超 `maxInputBytes`**
(solid 7z 前置数 GB 非图片数据即使不写盘也在此拦)、**全部**条目数超 `maxEntryCount`、
墙钟超 `maxElapsedMs` → 立即中止返回 `BudgetExceeded`。声明大小仅参考,以实际累计为准。
截断/命中须 `log()`(记忆:无声上限即撒谎)。

### 6.3 加密 / 坏档 / 特殊条目 —— 中(加密状态机,修 Codex 中 5f)
- 加密判定非二值:综合 `archive_read_has_encrypted_entries()`(可返 `DONT_KNOW`/
  `UNSUPPORTED`——不得据此判「未加密」)、逐条 `archive_entry_is_encrypted()`、以及
  读 header/data 时 `ARCHIVE_FAILED` + passphrase 错误文本;元数据加密时 entry 数不可信。
  综合判为 `Encrypted` → 「加密,暂不支持」,不崩、不留半档。
- 坏档/截断:**保留已抽完好条目、尽力展示可读页**(有图返 `Ok`,完全无图才
  `Corrupt`;Codex 片0/1 复核高4:此前统一清理误删完好条目)。仅**策略中止**
  (取消/预算/磁盘满)才丢弃全部临时。混合加密(有可读图 + 加密页)返 `Ok` 展示
  可读页,逐页加密提示为 UI 后续(v1 取舍)。
- 逐块取消/预算:非图片/加密/特殊条目的跳过改**可中断 drain**(逐 data block 查
  取消/时间/输入),不用不可中断的 `archive_read_data_skip`(复核高3)。
- 目录/符号链接/硬链接/设备/FIFO 条目 → 一律跳过不物化。

### 6.4 破坏性操作作用于临时副本 —— 中(路径级护栏,修 Codex 中 2d)
删/改名/移动/覆盖存作用于 `doc->currentPath()`(archive 模式为临时副本)语义错误。
护栏改**路径级** `isArchiveDerivedPath(path)`(不依赖 navigator 当前态,快照后仍有效);
批处理等插件对 archive 派生输入的删/改/移选项同护栏。导出/另存到包外允许。

### 6.5 生命周期 / 竞态 / 磁盘 —— 高
- **快照不悬空**:`ArchiveSession` 引用计数(§3.1),多图窗口持 `shared_ptr` lease →
  会话存活至窗口关闭(修 Codex 高 2a)。
- **进程级磁盘安全**(修 Codex 高 5d):每会话抽取前查可用空间 ≥ `minFreeDiskBytes`,
  且受单会话 `maxSessionBytes` 上限。**v1 实现取舍(片2复审中6)**:navigator 直持单个
  活跃会话(切走即 reset,无 lease 则临时清理),未落地设计初稿的独立
  `ArchiveSessionManager`(进程级总预算 + 并发会话上限 + LRU)。常见路径(单档浏览 +
  少量派生窗口)由单会话上限兜底;「多个 lease 会话并存累积磁盘」的极端场景为已知
  限制,**进程级管理器列后续增强**。
- **代际软取消**:新 setCurrent/析构推进代际 → 在飞物化逐块查停、回投丢弃、`QTemporaryDir`
  仅在无 lease 时释放(worker 不得在会话析构后触碰,注入执行器测试中 executor 先析构即满足;
  沿用 async-scan-ui-contract / multipage-session-paging-semantics)。
- **多实例清理安全**(修 Codex 中 5g):会话临时根名含 PID/实例 ID + 锁文件;开机清理
  仅删「锁文件所属进程已死 且 超最小年龄」的 JanusPic 会话目录,不误删在运行实例的会话。
  临时根 `QDir::tempPath()/JanusPic/archive/<instance>-<pid>-<n>`(同既有粘贴/下载临时根)。

### 6.6 原子写盘 —— 中
每条目写临时名,**成功且未超预算才标 `Materialized` 并发布**;写失败(磁盘满,注入
writeSink 可测)→ 标 `Failed`、删半文件、不进 `entries()`、必要时整体 `DiskFull`。

### 6.7 压缩包文件名编码 —— 高(中文漫画,修 Codex 高 5a)
获取顺序:① `archive_entry_pathname_utf8()`,得到且为合法 UTF-8 → 采用;② 否则取原始
`archive_entry_pathname()` 字节:先按 UTF-8 校验,合法 → 采用;非法 → 按 **GBK/CP936**
(Win32 `MultiByteToWideChar(936)`;Qt6 `QStringConverter` 无 GBK,故用系统 API)解码
(中文档主流);再不行 → latin1 兜底。**显示名(decoded)与落盘名(扁平索引安全名)
分离**(§2.2b),图片扩展名判定用 decoded 后缀。同包混合编码逐条独立判定(非全局
`hdrcharset`)。
**v1 取舍**:图片判定纯按扩展名过滤(漫画条目均有 `.jpg/.png/...` 扩展名);**无
扩展名图片的魔数兜底判图列后续增强**(需先读数据嗅探,与「非图片一律 skip」的单趟
成本权衡,Codex 复核中11)。

### 6.8 部署膨胀 —— 低
新增 5 个运行时 DLL(archive+bz2+lzma+lz4+zstd,zlib1 复用既有单源)。与 T11 瘦身张力
可接受(P0 招牌)。zlib1.dll 单源见 §4 片0。

### 6.9 registry 回退绕护栏 —— 低(规避)
archive 扩展名不进 `IImageSource::supportedExtensions()`,不参与 source 优先级链,不触发
既有回退绕护栏问题(记忆 imagesource-registry-fallback-bypasses-guards)。

---

## 7. 相关记忆 / 先例
- 异步契约:[[async-scan-ui-contract]]、[[multipage-session-paging-semantics]]
- 构建:[[stale-exe-abi-after-header-change]]、[[worktree-build-in-main-repo]]、
  [[build-test-release-config]]、[[commit-check-staged-leftovers]]、
  [[no-powershell-text-edit]]、[[powershell-commit-msg-quotes]]
- 第三方接入:libheif(SHARED IMPORTED + DLL 闭包)、libjxl(硬门防静默禁用)、
  jpeg62/T10.1(同名 DLL 竞写定案 → zlib1 单源)
- 护栏:[[imagesource-registry-fallback-bypasses-guards]]
- 测试:[[manual-qtest-exe-env]]
- 工作流:[[workflow-tdd-codex-review]]、[[codex-review-pipeline]]
