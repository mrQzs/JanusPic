# F21 · 压缩包浏览器工作台 UI(设计)

> 状态:**定稿**(阶段 A,Codex 设计审三轮全采纳:一审 4高5中2低 / 二审 1高5中3低 /
> 三审仅余 §7 口径同步一处,判「修正后可进入实现」——已修)。
> 规划来源:UI 缺口路线图 Part B 设计欠债①(批 1 尾项,★★★★ 浏览器 UI 片1-3 约 5-6d)。
> 引擎层(P44)已完成并四轮审收敛:`docs/design/F21-archive-direct-read.md`(单趟融合
> 抽取/两阶段命名/安全护栏/viewer 扁平流+lease)。本设计只做**文件浏览器工作台侧 UI**,
> 引擎抽取状态机/安全护栏/viewer 通道一律不动(路线图硬护栏)。
> 设计稿:`design_handoff_januspic/dc/JanusPic 压缩包直读.dc.html`(arcbar/loadbar/
> 虚拟目录树/网格/信息面板/状态栏/pwScrim/exScrim)。

## 1. 背景与现状(已核实)

- **引擎已在**:`core/src/ArchiveExtractor.{h,cpp}`(dll 私有)——`extractAll` 单趟融合
  + `finalizeNaturalOrder` 自然序重命名;`ArchiveEntry{id,displayPath,sortKey,suffix,
  declaredSize,actualSize,tempFilePath,state}`;`ArchiveOpenStatus` 十态分型;
  `looksLikeArchive/archiveExtensions` 探测。viewer 扁平流(MainWindow openPath 分流 →
  navigator 单会话 → 环绕翻页 + lease + 破坏性护栏)已上线并经手测修复
  (15cbc15:临时路径 setCurrent 保持会话)。
- **工作台三缺口**(路线图点名):① 归档在网格不显示([BrowseModel.cpp:92]
  非图片一律跳过);② 面包屑不进 .zip 层级(`BreadcrumbBar` 仅 setPath 磁盘段);
  ③ 无归档模式条;加密档只有 viewer 侧状态栏报错。
- **工作台数据链独立于 navigator**:`BrowseModel`(QDir 异步扫描 + 分组/排序/搜索 +
  Loading/Ready/Empty/Error 状态机)→ ThumbnailGridView/BrowseDetailsView/FileInfoPanel/
  状态栏;`FolderTreePanel` 是 QFileSystemModel 磁盘树(快速访问+收藏+文件系统);
  激活统一走 `d->activate`(文件夹→setDirectory,图片→`openImageRequested` 交看图窗)。
- **关键约束:`ArchiveExtractor` 不导出**(dll 私有,测试直接编入 .cpp)——ui 无法
  直接使用,须新增 core 导出面(§3.1)。

## 2. 目标与非目标

**目标**
- G1:磁盘目录网格/详情显示压缩包条目(i-archive 图标),激活即进入归档浏览模式。
- G2:归档模式三栏浏览——左侧虚拟目录树(由 displayPath 重建层级)、中部网格/详情
  (虚拟子目录 + 图片,复用既有分组/排序/搜索管线)、右侧信息面板归档字段。
- G3:面包屑归档感知:`磁盘段…\Comic.cbz\第01话`,压缩包段带图标高亮,各段可点跳转。
- G4:归档模式条(设计 #arcbar):名称+格式徽标+统计(N 张图片 · 解压 X MB · 压缩率)
  +「只读」徽标+「关闭压缩包」;抽取期为读取索引条形态(设计 #loadbar)。
- G5:归档内图片激活 → 交主窗以**完整 archive 上下文**打开并**定位到该条目**
  (viewer 环绕翻页可用,非孤立单图)。
- G6:错误分型呈现(加密/损坏/无图片/超预算/磁盘满)于工作台错误态,不崩。
- G7:归档模式下破坏性/持久化/快照型动作护栏禁用——**删除、新建文件夹、评分
  (CullStore)、收藏、放映选中**(一审高4/中9:放映把临时路径快照交长命窗口且无
  lease,退出归档即全悬空;新建文件夹在 currentDir() 语义错位)。临时路径一律不得
  进入任何持久层或跨生命周期快照;「归档态放映传 archivePath+id 列表+lease」列后续。

**非目标(列后续增强)**
- 密码输入 UI(设计 #pwScrim;引擎 §1.3 同列后续)——加密档本轮呈现分型错误态。
- 「全部抽取」按钮 + 抽取进度对话框(设计 #extractAllBtn/#exScrim,路线图片5)。
- 信息面板「抽取此项」、per-entry 压缩后大小/压缩率/CRC32(libarchive 无标准 API,
  引擎无此数据——附录 B#5:勿塞空壳;**整包**压缩率可算,见 §4.4)。
- 嵌套压缩包、渐进浏览(抽取中可看部分,引擎契约完成才全量)、归档内跨目录全局搜索
  (搜索沿用「当前(虚拟)目录内过滤」既有语义)。
- 进程级 `ArchiveSessionManager`(多会话磁盘统管,引擎 §6.5 已列后续)。

## 3. 方案与取舍

### 3.1 数据通道:core 导出 `ArchiveBrowseSession`(候选 A,推荐)

**候选 A(推荐):core 新增导出类 `ArchiveBrowseSession`,工作台独立会话。**
pimpl 封装私有 `ArchiveExtractor` + `QTemporaryDir` + 后台执行 + 代际取消;QObject 信号
上报进度/完成。工作台与 viewer 各持独立会话、生命周期解耦(浏览器关窗/切目录只影响
自己的临时目录;viewer 正看的页永不悬空)。

**候选 B(淘汰):复用主窗 navigator 会话**(`nav->setCurrent(archive)` 后工作台读
`entries()`)。淘汰理由:navigator 是主窗**当前导航状态**——工作台浏览归档会把用户
正在看的图切走;且 navigator 为单活跃会话,两窗抢会话互相顶替;`entries()` 只有临时
路径,displayPath/虚拟层级信息在 core 内部不出来。

**候选 C(淘汰):ui 直接链 libarchive 自行枚举。** 安全护栏(炸弹预算/编码/加密状态机
/zip-slip)全套在 `ArchiveExtractor` 内,ui 重写=双份护栏双份漏洞面;违背「引擎不动、
护栏唯一」的硬约束。

**代价声明(取舍)**:同一压缩包「工作台浏览 + 交 viewer 打开」会抽取两遍(双份临时
磁盘+时间)。典型漫画档亚秒~数秒、单会话 2GB 上限兜底;进程级统管属引擎侧后续增强
(§2 非目标)。换来的是两窗生命周期完全解耦(15cbc15 类交叉 bug 结构性免疫)。

### 3.2 激活打开:id+displayPath 双凭定位(navigator 尾插一探针)

归档内图片激活时,工作台发 `(archivePath, naturalId, displayPath)`;主窗
`openPathInArchive(...)` 记 pending 定位意图 → 走既有 `openPath` archive 分流 →
`kDirectoryScanCompleted`(Ok)后经**新定位接口** `nav->setCurrentArchiveEntry(
naturalId, displayPath)` 原子定位 → 成功则 `openCurrent` 开该页;失败(越界/档案
已变致 displayPath 失配/非 archive 模式)→ 回退开首页,不报错。

- **确定性依据**:两侧对同一文件跑同一 `extractAll + finalizeNaturalOrder`
  (stable_sort + QCollator numeric,id 在重命名前定,重命名失败不破坏 id)→
  自然序一致;displayPath 双凭核身堵「id 仍合法却指向另一图」的静默错位
  (一审高1+中5:TOCTOU 插删改名时 id 可合法而错位)。
- **必须原子定位接口、不得「取路径再 setCurrent」(一审高1 + 二审高1 两级击穿)**:
  navigator 的 `entries()` 是过滤/排序后的视图投影(applyView),索引必错位;
  且**取到正确路径再 `setCurrent(路径)` 仍会被击穿**——`setCurrent` 在过滤后的
  `m_entries` 认领临时页,目标被残留名称过滤排除时认领失败 → 释放归档会话按普通
  图处理。故定位接口为**非 const 原子操作**,在逻辑条目表内定位并保证视图可达:
```cpp
// IDirectoryNavigator 尾插(ABI append-only,同 isArchiveContext 探针先例):
// archive 模式下按逻辑自然序 id + displayPath 双凭定位(displayPath 匹配按
// 分隔符归一化后比较,§3.6)。成功 → 游标指向该条目并重建视图使其可达
//(若被当前名称过滤排除,清过滤重建——用户点开特定页,过滤让位于显式意图,
// 契约写明);失败(越界/失配/非 archive)→ 返回 false,导航状态不变。
virtual bool setCurrentArchiveEntry(int id, const QString& expectedDisplayPath) = 0;
```
- **淘汰候选**:①免探针索引 `entries()`(初稿)——视图投影击穿;②const 探针取
  路径 + `setCurrent`(一审稿)——`setCurrent` 的过滤认领二次击穿,回归用例还会
  因「过滤后目标恰可见」假绿。回归用例**必须**用「过滤后目标不可见」条件。

### 3.3 虚拟目录树:独立 `ArchiveTreePanel`(QTreeWidget)

`FolderTreePanel` 由 QFileSystemModel 驱动,虚拟层级塞不进(伪造 fs 节点=歧路)。
归档模式左栏以 QStackedWidget 切换到独立 `ArchiveTreePanel`:QTreeWidget 静态填充
虚拟树(条目 ≤2 万、目录数远小,无性能问题),根节点=压缩包名(i-archive),
子节点=虚拟目录(i-folder + 「N 项」徽标,对齐设计 .tnode 范式)。退出归档切回
磁盘树,FolderTreePanel 零改动。

### 3.4 归档模式条与进度分母

设计稿 loadbar 显示「0 / 187 条」定分母——但引擎单趟流式抽取**总数抽完才知道**
(ZIP 中央目录预列属引擎后续增强)。**取舍**:v1 读取索引条用不定进度(shimmer 动画,
设计 @janusShim 已备)+「正在读取压缩包… 已抽取 n 张图片」(`onEntryReady` 仅在
图片物化后回调——不统计非图/解压中条目,文案如实按「已抽取图片」口径,一审低11;
含大量非图或首条大图时计数暂 0 是诚实呈现);「n / N」形态留待引擎预列能力落地,
**设计偏差记录在案**。
就绪态 arcMeta:「N 张图片 · 解压 X MB · 压缩率 Y%」——压缩率 = 压缩包文件大小 /
Σ actualSize(整包口径可算,per-entry 不可)。

### 3.5 分隔符归一化(二审中4)

引擎 `decodePathname` 解码后**原样保存** pathname——含 `chapter\001.jpg`(反斜杠)
的档,树按 `/` 切分会整条落根层。**归一化落导出边界**:`ArchiveBrowseSession` 产
`ArchiveBrowseEntry` 时 `displayPath` 统一 `\`→`/`(引擎内部与 viewer 路径零改动);
`setCurrentArchiveEntry`(§3.2)的 displayPath 匹配**两侧归一化后比较**(navigator
逻辑表存的是引擎原样值,工作台发的是归一化值,直接字符串比较会失配)。测试补混合
分隔符 zip(生成器可直接写 `a\b.jpg` 条目名)。

### 3.6 引擎 additive:`ArchiveEntry.mtimeSecs`

设计稿详情列/信息面板含「修改」时间;Date 分组/排序需 mtime。临时文件 mtime=抽取
时刻(失真),原始时间在 `archive_entry_mtime`(libarchive 标准 API)。
**additive 决策**:`ArchiveEntry` 补 `qint64 mtimeSecs = 0`(私有结构加字段安全),
`extractAll` 读 header 时一行赋值(`archive_entry_mtime_is_set` 才取),配套单测。
不触抽取状态机/安全护栏/两阶段命名;viewer 路径不消费该字段,零行为变化。

## 4. 关键接口 / 类边界

### 4.1 core 导出面(新头 `core/include/janus/core/ArchiveBrowseSession.h`)

```cpp
namespace janus::core {

struct ArchiveBrowseEntry {          // 跨 DLL 值类型(镜像内部 ArchiveEntry 的浏览子集)
    int     id = -1;                 // 自然序索引(=两会话间定位坐标,§3.2)
    QString displayPath;             // 压缩包内相对路径(解码后;虚拟层级/显示名之源)
    QString tempFilePath;            // 物化临时文件(缩略图/详情直接可加载)
    QString suffix;                  // 小写扩展名
    quint64 bytes     = 0;           // 解压实际大小(actualSize)
    qint64  mtimeSecs = 0;           // 原始条目 mtime(§3.5;0=未知)
};

enum class ArchiveBrowseStatus {     // 镜像 ArchiveOpenStatus(数值一致,静态断言锁定)
    Ok, Cancelled, NotAnArchive, Encrypted, Corrupt, Empty, NoImages,
    BudgetExceeded, DiskFull, IoError
};

// 工作台归档浏览会话。**后台任务所有权契约(一审高2)**:每次 open() 创建一个
// task-owned 共享态 shared_ptr<TaskState>{QTemporaryDir, 取消令牌, epoch},worker
// 闭包捕获该 shared_ptr——close()/析构/换档只「置取消 + epoch++ + 释放自己的引用」,
// 临时目录随**最后一个引用**(即 worker 真正退出)析构删除,绝不在 worker 写入中
// 删目录;GUI 永不等 worker(不卡关窗)。close 后立即 open = 新 TaskState,新旧任务
// 经 epoch 隔离,旧 finished/progress 回投一律丢弃(回调核验 epoch)。
// TaskState 析构删目录失败(Windows 在飞句柄,一审中8/二审中1)→ 登记**进程级
// 线程安全 deferred registry**(core 静态,路径列表;TaskState 可能在 session 亡后
// 才由 worker 释放,故登记点必须进程级而非会话级)。重试触发点:任一
// ArchiveBrowseSession 的 open()/析构 + 静态 retryDeferredCleanup()(测试/退出可显
// 式调)。跨进程崩溃残留清理属引擎既有后续项(ArchiveSession.cpp 注:开机清理
// 未落地),本设计不兜。生命周期:调用方(BrowseModel)unique_ptr 持有,**构造
// 无 parent 参数**(结构性禁双重所有权,二审低2);与 viewer 的 navigator 会话
// 互不相识。
class JANUS_CORE_API ArchiveBrowseSession : public QObject {
    Q_OBJECT
public:
    static bool        isArchivePath(const QString& path);   // looksLikeArchive 转发
    static QStringList archiveExtensions();                  // 探测扩展名转发

    ArchiveBrowseSession();                                  // 无 parent(二审低2)
    ~ArchiveBrowseSession() override;                        // 取消在飞+弃引用(§上)
    static void retryDeferredCleanup();                      // deferred 目录重试删除

    void open(const QString& archivePath);   // 幂等防重入:Opening 期再调无操作
    void close();                            // 取消+清临时;可再 open(新档)

    ArchiveBrowseStatus status()  const;     // finished 前 = Ok 无意义,配 isLoading()
    bool                isLoading() const;
    QString             archivePath() const;
    quint64             archiveFileBytes() const;            // 压缩包自身大小(压缩率分子)
    QVector<ArchiveBrowseEntry> entries() const;             // 自然序;loading 期为空

signals:
    void progress(int entriesSoFar);         // onEntryReady 计数(queued 到 GUI 线程)
    void finished();                         // status()/entries() 就绪(含错误终态)

private:
    struct Impl; std::unique_ptr<Impl> d;    // pimpl:ArchiveExtractor/QTemporaryDir/
};                                           // 代际令牌,内部类型不出导出边界

}  // namespace janus::core
```
- worker 内回调经 `QMetaObject::invokeMethod(queued)` 回 GUI;完成回调绑定 session
  QPointer,亡即丢弃(引擎世代闸同款纪律)。
- **ABI**:新增导出头 = 全量重编质量门(记忆 stale-exe-abi-after-header-change);
  纯 additive,不改任何既有导出符号。

### 4.2 BrowseModel 归档模式(ui,可测核心)

```cpp
// 追加接口(既有磁盘语义零改动;归档模式=数据来源替换,分组/排序/搜索管线复用):
void enterArchive(const QString& archivePath);  // Loading→(finished)Ready/Error
void leaveArchive();                             // 释放会话,回 m_dir 重扫磁盘
void setArchiveInnerDir(const QString& rel);     // 虚拟子目录导航("" = 归档根)
bool     isArchiveMode() const;
QString  archivePath() const;
QString  archiveInnerDir() const;
QString  archiveDisplayName() const;             // 文件名(模式条/面包屑/状态栏)
int      archiveTotalImages() const;             // 全包图片数(模式条统计)
quint64  archiveTotalBytes()  const;             // Σ解压大小
quint64  archiveFileBytes()   const;             // 压缩包自身大小(压缩率)
signals: void archiveLoadProgress(int n);        // 「已抽取 n 张图片」计数
```

**统一双源状态机(一审高3,核心不变量)**:引入 `SourceMode { Disk, Archive }` +
单调 `m_sourceEpoch`——**所有**数据入口(`setDirectory`/`enterArchive`/`leaveArchive`
/`setArchiveInnerDir` 触发的视图重建除外)先 `++m_sourceEpoch` 并失效另一源:
- `setDirectory`(任何来源:面包屑磁盘段/向上/树/历史):epoch++,若 Archive 模式
  先释放会话(close),回 Disk 扫描——「归档中开磁盘目录 = 隐式退出归档」;
- `enterArchive`:epoch++,取消在途磁盘扫描(既有 m_generation 并入 epoch 语义),
  释放旧归档会话(A→B 换档),Loading;
- `leaveArchive`:epoch++,close 会话,回 `m_dir` 重扫;Loading 期调用同样有效
  (取消抽取);
- 会话 `finished`/`progress` 回调核验三元组:mode==Archive && epoch 匹配 &&
  发信 session 指针 == 当前 session,任一不符即丢弃;磁盘 `onScanFinished` 同理
  核验 mode==Disk && generation(现有)&& epoch。
- `setArchiveInnerDir` 仅 Ready 态生效(Loading/Error no-op);
- 测试固化交叉序列六条:磁盘扫描中 enterArchive / archive Loading 中 setDirectory /
  enterArchive(A) 后立即 enterArchive(B) / Loading 中 leaveArchive / Loading 与
  Error 态 setArchiveInnerDir no-op / 归档态磁盘导航隐式退出。
- `Kind` 追加 `Archive`(磁盘网格中的压缩包条目)与 `ArchiveDir`(归档内虚拟子目录);
  磁盘扫描 worker 对 `archiveExtensions()` 命中者不再跳过。`Entry` 追加
  `int naturalId = -1`(一审中6:归档图片条目携带逻辑 id,激活时与 displayPath
  一并发出;磁盘条目恒 -1)。**Kind 不变量矩阵(二审中3,固化并测试)**:

  | kind | isFolder | 容器 | totalImages | totalFolders | 激活行为 |
  |---|---|---|---|---|---|
  | Folder | true | folders | ✗ | ✓ | setDirectory |
  | **Archive** | **true**(可进入不可解码,信息面板沿 isFolder 免解码) | folders(与文件夹并排) | ✗ | **✗**(独立 `totalArchives()`) | enterArchive |
  | **ArchiveDir** | **true** | folders(归档模式) | ✗ | ✓(归档模式口径=虚拟目录数) | setArchiveInnerDir |
  | Image/Raw/Gif | false | images | ✓ | ✗ | 打开 |

  `totalFolders()` 现实现= `m_folders.size()`,须改按 kind==Folder(磁盘)/
  kind==ArchiveDir(归档)计数;状态栏磁盘态可显「· K 个压缩包」(totalArchives>0
  才显)。activate 的 `isFolder→setDirectory` 分支改按 kind 分流(片4)。测试补
  「磁盘目录同时含图片+文件夹+压缩包」的三方统计断言。
- **排序/分组/搜索状态的保存恢复(一审中6 + 二审中2 收口)**:快照/恢复按**源迁移
  方向**定,与调用入口无关——**Disk→Archive 才快照**磁盘四元组(sortMode,
  descending, groupMode, search),切归档默认 (Name, 升序, Name 分组, 搜索清空);
  **Archive→Archive(换档)保留原磁盘快照不覆盖**;**Archive→Disk 一律恢复**
  (`leaveArchive` 与 `setDirectory` 隐式退出同规则)。补 `QString search() const`
  getter(现状只有 setSearch,窗口层无从读回);窗口层在 `reset` 后从 model 读回
  四元组同步工具栏(分段/下拉/搜索框),不各自为政。
- 虚拟树构建为**纯静态函数**(TDD 主战场)。**树 DTO 落中立头**(一审中7:片2 控件
  与片3 model 都要用,放 model 头则「纯控件片」不成立)——新 `ui/src/ArchiveTreeNode.h`
  (纯 struct,无 Widget/Model 依赖,片2 引入):
  `struct ArchiveTreeNode { QString name, relPath; QVector<ArchiveTreeNode> dirs; int imageCount = 0; }`
  片3 在 BrowseModel 提供 `static ArchiveTreeNode buildArchiveTree(const QVector<ArchiveBrowseEntry>&)`
  ——从 displayPath 前缀重建层级(分隔符 '/',引擎解码后统一);当前虚拟目录视图 =
  直属子目录(Kind::ArchiveDir,Entry.path=relPath)+ 直属图片(Entry.path=tempFilePath,
  **Entry.name=displayPath 末段**——显示原条目名而非带索引前缀的临时名)。
- 归档模式排序默认 Name 升序(=自然序,与 viewer 翻页序一致);Date/Size 可用
  (mtimeSecs/bytes);分组默认 Name(Date 分组按 mtimeSecs 正常工作)。
- 错误分型:`State::Error` + detail 文案表(Encrypted「已加密——密码支持在路上」/
  Corrupt「无法读取:文件损坏或格式不支持」/ NoImages「不含可显示的图片」/
  BudgetExceeded / DiskFull / IoError);Empty 态沿用。

### 4.3 UI 控件(纯控件,不接 model)

- **`ArchiveModeBar`**(新 `ui/src/ArchiveModeBar.{h,cpp}`,设计 #arcbar/#loadbar
  双形态):
  - 加载态:i-archive + 「正在读取压缩包…」+ shimmer 条 + 「已抽取 n 张图片」
    (口径同 §3.4,二审低1 统一);
  - 就绪态:i-archive + 名称(加粗)+ 格式徽标(ZIP/CBZ/RAR/7Z,accent 药丸)+
    「N 张图片 · 解压 X MB · 压缩率 Y%」+「只读」徽标 + 右侧「关闭压缩包」按钮
    (`closeRequested()` 信号);
  - fontMetrics 布局、主题令牌重着色(retint 口径同仓例),窄窗 meta 段可省略。
- **`ArchiveTreePanel`**(§3.3):`setTree(const ArchiveTreeNode& root, const QString&
  archiveName)`(中立头 DTO,§4.2)/ `setCurrentDir(rel)` 高亮 / `navigate(rel)` 信号;
  节点行=图标+名+计数徽标(.tnode 范式)。
- **`BreadcrumbBar` 扩展**:`setArchiveContext(const QString& diskDir,
  const QString& archiveName, const QString& innerRel)`(归档段 i-archive 图标 +
  accent 着色);新信号 `archiveNavigate(const QString& innerRel)`;磁盘段点击仍发
  `navigate(dir)`(=退出归档语义,窗口层处理)。

### 4.4 FileBrowserWindow / MainWindow 接通(胶水)

- activate 分流:Kind::Archive → `model->enterArchive(path)`;Kind::ArchiveDir →
  `model->setArchiveInnerDir(rel)`;归档内图片 → `emit openArchiveImageRequested(
  model->archivePath(), e.naturalId, displayPath)`(双凭,§3.2);磁盘条目原语义不变。
- 左栏 QStackedWidget:磁盘树 ↔ ArchiveTreePanel;arcbar 插在 browsebar 下方,
  仅归档模式可见。
- 护栏(G7,一审高4/中9 扩面):归档模式下「删除」「新建文件夹」「放映选中」
  action 一律置灰;`FileInfoPanel` 新增 `setReadOnly(bool)`(评分星禁用——现状
  直写 CullStore 无只读口);收藏切换禁用;右键菜单同步。测试断言 CullStore/收藏
  服务在归档会话全程**零新增临时路径记录**。
- 信息面板归档字段:归档名/类型(kind + 图像)/尺寸/原始大小/修改(设计字段的引擎
  可支持子集,§2 非目标列缺项)。
- 状态栏:statusLeft 归档态「Comic.cbz · N 张图片 · 解压 X MB」;选中段沿用。
- MainWindow:`Q_INVOKABLE void openPathInArchive(const QString& archivePath,
  int naturalId, const QString& displayPath)`——记 pending 双凭 + `openPath(archivePath)`;
  `onDirectoryScanCompleted` archive Ok 分支经 `setCurrentArchiveEntry(id, displayPath)`
  原子定位消费 pending(false→首页;每次 archive seed 受理时清旧 pending,防跨档
  残留)。app 组装层接 `openArchiveImageRequested`。
- navigator 尾插定位接口 `setCurrentArchiveEntry`(§3.2)由 `ArchiveEntrySource`
  逻辑条目表实现(未投影,过滤挡道清过滤重建视图),非 archive 模式返回 false。

## 5. 分片计划(每片可独立提交)

| 片 | 范围 | 性质/依赖 |
|---|---|---|
| **片1 · core 导出会话+定位接口** | `ArchiveBrowseSession`(pimpl + task-owned shared state + 取消/epoch + deferred registry)+ `ArchiveEntry.mtimeSecs` additive + displayPath 归一化(§3.5)+ 状态镜像静态断言 + `IDirectoryNavigator::setCurrentArchiveEntry` 尾插(ArchiveEntrySource 逻辑表原子定位);单测:fixture zip 现生成→open→QTRY finished→自然序/进度计数/mtime/混合分隔符;close/析构在飞安全(worker 持股目录不被抽走);换档 epoch 隔离;定位接口 id+displayPath 双凭、**过滤后目标不可见仍定位成功**(二审高1 条件);deferred registry 注入重试;错误分型(样张复用) | 新导出头=全量重编门 |
| **片2 · 纯控件** | `ui/src/ArchiveTreeNode.h` 中立 DTO + `ArchiveModeBar` 双形态 + `ArchiveTreePanel` + `BreadcrumbBar::setArchiveContext`;控件单测(形态切换/文案/信号/段点击/fontMetrics) | 纯 UI;**提交序先于片3**(DTO 头归本片,二审中5) |
| **片3 · BrowseModel 归档模式** | `buildArchiveTree` 纯函数 TDD + 双源状态机(SourceMode+epoch,交叉序列六条)+ enterArchive/leave/innerDir + Kind/naturalId 扩展(磁盘扫描收编归档条目)+ 排序状态快照恢复(§4.2 迁移规则)+ search() getter + 错误分型文案 + 进度信号 | 依赖片1 + 片2 的 `ArchiveTreeNode.h`(仅头);实现可与片2 并行开发,提交序在后 |
| **片4 · 接通 + E2E + 护栏** | FileBrowserWindow 全接线(activate 分流/左栏切换/arcbar/信息面板 setReadOnly/状态栏/删除·新建文件夹·放映·评分·收藏护栏)+ `MainWindow::openPathInArchive` 双凭定位 + E2E | 依赖片1-3 |

E2E(offscreen,`QTRY_*` 泵事件):浏览器开 fixture 目录见 .cbz 条目 → activate →
QTRY Ready → 断言 arcbar/虚拟树/网格条目/面包屑归档段 → 进虚拟子目录 → 图片 activate
断言 `openArchiveImageRequested(archive, id, displayPath)` → 关闭压缩包回磁盘 +
**QTRY 断言会话临时目录最终消失**(loader 排水后 deferred 清理收敛,一审中8);
主窗侧:`openPathInArchive(fixture, 3, "第01话/004.jpg")` → QTRY opened → 断言当前
页=自然序第 4 条;**viewer 预置「使目标不可见」的名称过滤 + 非默认排序后定位仍
成功**(二审高1:目标恰可见会假绿,条件必须是不可见);displayPath 不匹配 → 回退
首页;加密/损坏档进浏览器 → Error 分型文案不崩;
归档模式删除/新建文件夹/放映 action 置灰 + 评分星只读 + CullStore 零临时路径新增。

## 6. 测试计划(离线化)

- fixture 以测试内**现生成**为主(libarchive write API,先例
  `tests/ArchiveExtractorTest.cpp:30` 生成器,zip/基础 7z);入库真实样张在
  **`PicTest/archives/`**(README 注来源;一审低10 更正:`tests/fixtures/archive/`
  不存在,勿按此接 CMake 宏);含子目录层级 zip(「第01话/001.jpg … 第03话/…」)
  供虚拟树断言,rar/加密/损坏样张按 PicTest 实际清单复用。
- `buildArchiveTree` 纯函数矩阵:扁平无目录/多级嵌套/同名前缀(`a/` vs `ab/`)/
  仅根图片/深层空链(无直属图片的中间目录)/2 万条目性能冒烟。
- BrowseModel 归档模式:QTRY Ready 后断言分组/排序/搜索管线在归档条目上工作;
  innerDir 导航;leaveArchive 回磁盘重扫;enterArchive 幂等/换档;**会话释放后
  在飞缩略图安全**(解码失败灰块,不崩——ThumbnailLoader 代际守卫既有行为)。
- 控件单测按仓例(offscreen + `-o file,txt`;记忆 manual-qtest-exe-env)。
- 质量门:每片全量 `cmake --build` + 全量 `ctest -C Release`(187 基线);
  片1 改导出面全量重编;同构建树不并发双 ctest。

## 7. 风险与安全

- **双会话双抽**(§3.1 取舍):磁盘/时间 ×2,单会话预算兜底;SessionManager 后续。
- **id 定位 TOCTOU**:压缩包在两次抽取间被改 → id 错位/越界 → 回退首页(声明取舍,
  与所有查看器同级窗口)。
- **临时路径进持久层**(G7 护栏):删除/收藏/评分/最近文件——工作台归档模式一律
  禁用或不记;交 viewer 的恒为 archivePath(viewer 侧 RecentFiles 记压缩包路径,
  既有行为)。
- **会话释放 vs 在飞加载(一审中8 收紧)**:leaveArchive 先发 reset(视图清空、
  `clearPending` 清排队),后 close 会话;`clearPending` 不等**正在解码**的任务——
  Windows 在飞句柄可致 `QTemporaryDir` 删除部分失败 → 失败路径登记**进程级
  deferred registry**(§4.1;TaskState 可晚于 session 释放,不存在「本会话」重试),
  由后续任一会话 open/析构或 `retryDeferredCleanup()` 重试;**跨进程崩溃残留明确
  不在本设计范围**(引擎 PID 锁开机清理未落地,属其后续项)。E2E 以「QTRY 目录
  最终消失」断言收敛,不以「不崩」代替。
- **抽取中关窗/切目录(一审高2 契约)**:close/析构仅「置取消 + 弃引用」,临时目录
  随 worker 退出释放;GUI 永不等 worker,worker 永不触已亡 session(回投 QPointer +
  epoch 双验——片1 单测覆盖)。
- **加密/损坏**:分型错误态,不崩、不半态(引擎已保证「策略中止才清临时」)。
- **QSS/自绘纪律**:hitButton 全件命中/FontChange 重算/无障碍名/焦点环(护栏清单);
  `role=` 属性确保命中(S-BROWSE cda8ccc 教训)。
- **两条归档入口归口**(路线图风险点):工作台会话与 viewer 会话物理隔离(§3.1),
  交互仅经 `(archivePath, naturalId)` 值语义——15cbc15 类「一窗清另一窗临时目录」
  结构性不可能。

## 8. 相关记忆 / 先例
[[async-scan-ui-contract]]、[[stale-exe-abi-after-header-change]]、
[[manual-qtest-exe-env]]、[[imagesource-registry-fallback-bypasses-guards]]、
[[workflow-tdd-codex-review]]、[[codex-review-pipeline]];
先例:F21 引擎文档(抽取契约)、S-BROWSE 返工(browsebar/crumb/tnode 范式)、
15cbc15(跨会话临时目录教训)。
