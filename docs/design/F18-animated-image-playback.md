# F18 · 动图播放加固与 APNG 补全(设计)

> 规划来源:产品差距分析 F18「GIF/WebP/APNG 动图播放」,痛点榜第 1 位。
> 结论先行:**GIF/WebP 动画播放已实现、已测试、已随分发**(88ebf2e,FR-IO-4),
> 差距文档「被 16-bit 管线改造禁用至今」记述过时。本设计的范围是三个真缺口:
> APNG 完全不支持、集成层 E2E 测试空白、大 GIF 打开探测卡 UI。

## 1. 背景与现状核实

### 1.1 已实现部分(核实证据)

| 集成点(差距文档所列) | 现状 | 证据 |
|---|---|---|
| QImageReader 多帧 + QMovie | ✅ 已落地 | MainWindow.cpp `onDocumentEvent(kDocumentOpened)`:动画后缀二次探测 → `QMovie` → `ImageView::setMovie`;invalid 回退静态帧 |
| 16-bit 管线旁路 | ✅ 已解决 | `ImageView::updateSourceAndDisplayBase` 单点降 8;「QMovie 帧恒 8-bit,动画路径零额外开销」 |
| FrameCache 关系 | ✅ 已解决 | 动画帧不入 LRU;全尺寸保证走 view 分支(`ensureFullCurrentImage` 注释:「QMovie 不入缓存 downscaled 恒 false」) |
| 编辑态策略 | ✅ 语义自洽 | 动画开图 `m_undoStack->clear()` → undo/redo 置灰;编辑插件仍可用,`applyImage` 冻结当前帧为静图,`pushState` 在 cursor<0 时 `reset(state)` 起链(首个编辑不可撤,无空帧回退) |
| 解码插件分发 | ✅ 在位 | windeployqt 未排除 imageformats;`bin/Release/imageformats/` 实测含 qgif.dll、qwebp.dll |
| 单元测试 | ✅ 6 用例绿 | ImageViewAnimationTest(ctest #118 Passed;其中 5 例为 ImageView 生命周期,1 例仅验证 QMovie/夹具本身,「显示源随帧推进」由本次片1 E2E 补证) |

### 1.2 真缺口

1. **APNG 零支持**:Qt 6.10.1 的 Qt6Gui.dll 与全部 imageformats 插件中均无
   acTL/fcTL 块标识(实测 strings 扫描),qpng 只解首帧。现探测集合
   `kAnimExts{gif,webp,apng}` 中的 `apng` 是死条目(supportsAnimation 恒 false
   → 永远走静态路径);且真实世界 APNG 绝大多数以 `.png` 为后缀,连探测都不进。
2. **集成层 E2E 测试空白**:现有覆盖=5 个 ImageView 生命周期用例 + 1 个
   QMovie 夹具自验;MainWindow 的探测分支、动画态 undo 置灰、切图停播、编辑
   冻结语义、显示源随帧推进均无测试固化——本次任何改动都无回归网。
3. **大 GIF 打开卡 UI**:探测用 `reader.imageCount() != 1`,qgif 的 imageCount()
   须扫描整个文件数帧(技术审核报告 2026-07-09 §格式矩阵已记「大 GIF 卡 UI」)。
   几十 MB 的 GIF 在 GUI 线程同步全文件扫描,打开明显顿挫。
4. **文档过时**:差距文档 F18 主条目、§3.1 F13 附注「打开动画 WebP 给仅显示首帧
   提示」、痛点表第 1 行「动画被禁用」、§5 「动图播放恢复」均与代码不符。

## 2. 目标与非目标

**目标**
- G1:APNG 动画播放(含 `.png` 后缀的 APNG 识别),恶意输入不可利用。
- G2:MainWindow 动画集成语义全部有 E2E 测试固化。
- G3:大 GIF 打开探测不再全文件扫描。
- G4:差距文档相关记述更正。

**非目标**
- 动画的逐帧编辑/重新导出(编辑=冻结当前帧,维持现语义)。
- QMovie 帧解码移出 GUI 线程(技术审核 §10 的性能项,独立立项)。
- 动画缩略图(缩略图栏仍显首帧)。
- AVIF/JXL 等新格式(F19/F20 另立)。
- 播放控件 UI(暂停/步进/速度)——竞品免费档也无,留待用户反馈。

## 3. 方案与取舍

### 3.1 APNG 解码(G1)

**备选 A(推荐):自研组帧器 `ApngDecoder`(core 纯逻辑)+ 帧序列播放器**

原理:APNG 是标准 PNG 块流的超集。解码器只做**块级重组**,不做像素解码:

```
walk chunks → 读 acTL(帧数/循环数)、每帧 fcTL(x,y,w,h,delay,dispose,blend)
每帧:fdAT(去 4 字节序号)→ IDAT,拼 [IHDR(w,h 改帧尺寸) + 白名单辅助块
     (PLTE/tRNS,解码必需且天然有界) + IDAT + IEND]
     → QImage::fromData(交 Qt 内建 PNG 解码,16bpc 自然支持)
按 fcTL 的 dispose_op/blend_op 在 ARGB32 画布上合成 → 全帧序列 + 延时表
```

- 无新第三方依赖;像素解码、zlib 全复用 Qt;自研解析的控制块
  (IHDR/acTL/fcTL/fdAT)自行校验 CRC(一审中6:这些块不经 Qt,损坏须
  显式拒绝而非静默错播)。
- 纯函数核心(QByteArray → `ApngResult{frames, delaysMs, loopCount}`),
  离线可测,恶意输入矩阵可穷举。
- 淘汰理由不成立的顾虑:块解析工作量小(单文件 ~400 行),仓库已有
  WIC 容器解析、GIF 字节级夹具等同复杂度先例。

**组帧状态机(一审中5,两种合法结构显式定义)**:
- fcTL 出现在 IDAT 之前 → 默认图(IDAT)即动画第 1 帧;
- IDAT 前无 fcTL → 默认图**不属于动画**,动画画布从全透明黑起步,
  第 1 动画帧来自首个 fdAT;
- 第 1 动画帧的 `dispose_op=PREVIOUS` 按 `BACKGROUND` 处理(规范要求);
- 每帧输出=完整合成画布(消费方无需理解增量语义)。

**执行线程与世代令牌(一审高2 + 二审高1/高2/高4/中5)**:`decodeApng`
纯函数本身同步,MainWindow 不得在 GUI 线程直调全帧解码。接入契约:
- **静态首帧照常显示**(qpng 本就能解 APNG 默认图,无视觉空窗),解码任务
  投递 worker(QtConcurrent 先例)。
- **读取前门禁(二审高2)**:worker 内 QFile 打开后先查大小,再**限量读
  64MB+1 字节**判超限(不单信 QFileInfo::size,防查后增长);GUI 线程不得
  构造整文件快照。
- **世代令牌失效点全集(二审高1)**:世代计数在 kDocumentOpened、
  kDocumentLoading、kDocumentClosed、kDocumentError 以及**编辑冻结**
  (recordEditState)
  处一律自增;发起时捕获,完成回主线程时不匹配即丢弃。三条对应 E2E:
  解码中关档、解码中开新图(loading 未 opened)、解码中编辑冻结。
- **单槽状态机 + 协作取消(二审高4 + 三审高2 定案)**:严格**一个 active
  任务 + 一个 latest-wins pending 请求**——新请求到来:置 active 的取消
  旗标,pending 槽覆写为最新请求;active 结束(含被取消)时若有 pending
  则启动之。取消令牌**每任务独立**(`std::shared_ptr<std::atomic<bool>>`,
  worker 闭包共同持有——关窗后 worker 读令牌不悬挂;令牌永不复位复用,
  旧任务不会错过取消)。`decodeApng` 的检查点:预解析块循环每迭代、每帧
  重组前、`QImage::fromData` 前——已置位的 64MB/8192 块任务不再完成
  全部预解析。
- **文件快照一致性(二审中5)**:发起时捕获 (size, lastModified),安装前
  复核不一致即丢弃(首帧与动画不得来自不同文件版本;更强一致性不追求,
  与所有查看器同级的固有 TOCTOU 窗口);完成回调绑定 MainWindow context
  (QObject 接收者),关窗自动断开。

**备选 B:libpng + apng 补丁(vcpkg feature)**
淘汰:引入整套第三方解码面只为组帧;vcpkg 补丁版 libpng 与 Qt 内建 libpng
符号共存有 ODR 风险;运行时依赖清单、delay-load 验证(记忆
msvc-delayload-verification-pattern)全套成本远超收益。

**备选 C:降级提示(检测到 acTL → 状态栏「APNG 动画暂不支持」)**
淘汰(作为兜底保留):不解决痛点;但**作为 A 的失败语义保留**——解码超预算
/组帧失败时回退首帧,不提示错误(文件本身可显示)。

**播放通道两个子选项**:
- (i) 做成 QImageIOHandler 静态插件,QMovie 直接可用 → 淘汰:Q_IMPORT_PLUGIN
  静态注册 + json metadata 构建接线繁琐,且 QMovie 内部行为(jumpToFrame、
  CacheMode)对自研 handler 的调用序不可控,调试面大。
- (ii)(推荐)`FrameSequencePlayer`(ui 层,QTimer + 帧表,信号
  `frameChanged(QImage)`),ImageView 增 `setFrameSequence(...)` 通道,与
  `setMovie` 平行、互斥(彼此 stop)。全帧预解码驻留,受预算护栏(§6)约束。

### 3.2 大 GIF 探测优化(G3)

现状:`supportsAnimation() && imageCount() != 1`,qgif 全文件扫描且逐帧计数。

**备选 A(推荐,一审后升级):结构化图像描述符计数(零解码,早退,带预算)**
GIF 块结构是长度前缀的(扩展块/图像数据均为 255 字节内的子块链),不解
LZW 即可行走:数图像描述符(0x2C),**第 2 个完整可读的描述符即停**。
多帧 GIF 成本=行走到第二帧描述符(通常在文件头部数 KB 内);单帧 GIF
成本=纯 IO 行走(零 LZW/零分配);任何情形都不解码像素。
- **行走双预算:32MB 字节 + 256K 迭代次数(二审高5 + 三审高3)**:字节
  预算挡不住千万级 1 字节子块在 32MB 内制造的小 IO 风暴,迭代数预算兜底
  (数据子块长 1..255B、0 为终止块,真实编码器像素数据接近满块,26 万次
  迭代 ≈64MB 满块,余量充足)。超任一
  预算按静态取舍——首帧数据 >32MB 的动画 GIF 漏判为静态(已声明取舍:
  该量级 qgif 播放本身不可用);预算先于任何读检查(三审低1);测试注入
  先例 WicImageSource::setMaxPixelsForTest,恢复走作用域守卫(三审低2)。
- **描述符结构完整才计数(二审中1 + 三审中5 + 四审中3)**:9B 描述符
  可读、宽高非零、LZW 码长 ∈[2,8](GIF89a 规范界)、至少一个非空数据
  子块、子块链完整——合法首帧后追加裸 0x2C 或「结构完整但零数据」的
  幻影帧均不得判为动画(否则进 QMovie 通道且清撤销基态)。不解 LZW,
  「结构完整」不证像素流有效,流坏由 QMovie 自身容错(五审低1 口径)。
格式识别仍走 QImageReader 内容嗅探(错后缀安全),仅确认为 gif 后做结构行走。
畸形文件安全性:行走只做长度跳转+计数,越界/截断/超预算即停,判定回退
静态,由文档打开路径给错误态;误判送入 QMovie 亦安全(QMovie 自身容错)。

**备选 B:读首帧 + canRead 探第二帧**
淘汰(一审中7):canRead 语义正确且单帧 GIF 行为兼容,但 read() 在文档
已解过首帧后于 GUI 线程重复全量解码一次首帧——巨型单帧 GIF 反而劣化;
「不再全扫」对帧间巨型扩展块也不成立。

**备选 C:GIF 一律按动画走,运行时自纠(movie 停止且仅 1 帧 → 转静态)**
淘汰:单帧 GIF 先入动画路径再回迁,undo/编辑可用态闪变,E2E 语义复杂化;
且回迁时机(finished 信号)与切图竞态。

性能口径(一审中7,可测化;五审低2 修正):多帧 GIF 探测 IO 上限=至
第二个结构完整图像数据链的终止块,或先触发字节/迭代预算;
单帧 GIF 探测=一次顺序 IO 行走,无解码;两者均不劣于现状(现状 imageCount
同为全文件行走且在多帧时不早退)。WebP 的 imageCount() 读 ANIM 头,便宜,
维持原判定。

### 3.3 `.png` 后缀 APNG 识别(G1 子项)

后缀 ∈ {png, apng} 时做**按块边界的流式嗅探**:从 PNG 签名起逐块行走
(只读 8 字节块头,payload 用 seek 跳过,不整读),遇 `acTL` → 动画候选,
遇 `IDAT` → 静态,二者先到者定。行走受探测预算约束(≤64 块且累计偏移
≤4MB,防恶意长辅助块链拖 IO);超预算按静态处理——此为已声明的取舍
(一审中4:acTL 规范仅要求位于 IDAT 前,前置巨型 iCCP/iTXt 的合法 APNG
会漏判为静态,代价=不动画,无功能损失;不再声称「零行为变化」)。
静态 PNG 的常规代价=块头行走到首个 IDAT(通常 <10 块、纯 seek),可忽略。

### 3.4 既有集成决策(维持并测试固化)

- **FrameCache**:动画帧不入 LRU(现状);APNG 全帧驻留于 Player,受自身
  预算上限,不占 FrameCache 预算;切图 stop 即释放。
- **编辑态**:不置灰编辑入口——「取动画当前帧编辑另存」是真实用法;编辑即
  冻结静帧、undo 从冻结帧起链(现语义)。APNG 走同一 applyImage 通道,天然一致。
- **16-bit 旁路**:APNG 可能 16bpc,`updateSourceAndDisplayBase` 的
  isDeepColor 降 8 已覆盖;合成画布统一 ARGB32。

## 4. 关键接口与类边界

**可测核心(core,无 UI 依赖)**
```cpp
// core/include/janus/core/ApngDecoder.h(已随片2 落地)
namespace janus::core {
struct ApngFrame { QImage image; int delayMs = 0; };
struct ApngResult {
    QVector<ApngFrame> frames;   // 合成后的完整画布帧(非增量区域)
    int  loopCount = 0;          // 0 = 无限;num_plays>INT_MAX 钳 INT_MAX
    bool valid()   const { return !frames.isEmpty(); }
};
// data=整文件字节(调用方读取前先做大小门禁,见 §3.1/§6)。
// cancel 非空时逐帧检查,置位尽早返回 invalid(二审高4)。
ApngResult decodeApng(const QByteArray& data,
                      const std::atomic<bool>* cancel = nullptr);
// 按块边界流式嗅探(唯一契约,二审中4 撤销 8KB 旧口径):acTL 先于
// IDAT → true;预算 ≤64 块且累计偏移 ≤4MB,超预算按静态。
bool isApng(QIODevice& io);
}
```

**UI 胶水**
```cpp
// ui/src/FrameSequencePlayer.h — QTimer 驱动,QObject 生命周期随 parent。
// 时间契约(一审高3):帧间隔 = max(源延时, kMinFrameDelayMs=20);单次
// timeout 只推进一帧(0 延时序列不得饿死事件循环);loopCount=0 无限循环,
// 非 0 播满即 stop 停在末帧。
class FrameSequencePlayer : public QObject {
    void start(); void stop();
signals: void frameChanged(const QImage&);
};
// ImageView:
void setFrameSequence(janus::core::ApngResult seq);  // 与 setMovie/setImage 互斥
```

**MainWindow 探测函数抽出为可测自由函数**(片1 顺带):
```cpp
// 返回 None / QMovieBacked / ApngBacked。内部:后缀过滤 → QImageReader
// 内容嗅探定格式 → gif 走结构化描述符计数(§3.2)/ webp 走 imageCount /
// png|apng 走块边界 acTL 嗅探(§3.3,片3 接入)。
AnimProbe probeAnimation(const QString& path);
```
注:现 QMovie invalid 的静态回退分支(MainWindow)保持为纯防御——探测
判动画与 QMovie 构造之间仅剩文件 TOCTOU 窗口,无稳定注入点,不承诺 E2E
(一审中8);以注释记录取舍。

## 5. 分片计划(每片可独立提交)

| 片 | 内容 | 性质 |
|---|---|---|
| 片1 | MainWindow 动画集成 E2E 测试固化现状(GIF 开→播且显示源随帧推进;WebP 开→播;切静态图→停;动画开图清编辑历史;编辑冻结为静帧;单帧 GIF 保持静态可编辑)+ 探测抽出 `probeAnimation` + GIF 结构化描述符计数替换 imageCount | 加固,零新功能 |
| 片2 | `ApngDecoder` 纯逻辑 TDD:合法 2 帧夹具组帧;两种默认图结构(fcTL 是否在 IDAT 前)×透明初始画布;dispose(NONE/BACKGROUND/PREVIOUS)×blend(SOURCE/OVER)矩阵;首动画帧 PREVIOUS→BACKGROUND;16bpc 降 8;控制块 CRC 拒绝;恶意输入矩阵(§6) | 新核心 |
| 片3a | `FrameSequencePlayer` 单元:时间钳制(0/极短延时)、单 timeout 单帧、有限循环停末帧、stop 幂等 | 接通·播放器(一审拆分) |
| 片3b | `ImageView::setFrameSequence` 与 setImage/setMovie/clearImage 四向互斥停旧;朝向复位与逐帧变换对齐 setMovie 语义 | 接通·视图 |
| 片3c | `probeAnimation` 接块边界 acTL 嗅探 + MainWindow worker 异步解码(读取前门禁+单槽取消+快照复核)+ 世代令牌失效点全集 + E2E(.apng/.png 后缀各一;世代用例三条:解码中关档/开新图/编辑冻结) | 接通·集成 |
| 片4 | 差距文档更正(F18 条目、F13 附注、痛点表第 1 行、§5 表)+ 全量构建 + 全量 ctest -C Release + 记忆沉淀 | 收尾 |

依赖:片2→片3a→片3b→片3c;片1 与片2 无冲突可并行推进。

## 6. 风险与安全

**APNG 输入不可信(核心风险)**——全部在 `decodeApng` 内闸,任一越限
→ invalid(调用方回退首帧静显,不提示错误):
- **峰值工作集总闸(一审高1 + 二审高3 + 三审高1 记账定案)**:输出帧为
  完整合成画布,像素侧同时驻留最坏=输出帧表(帧数×4B/px)+ 合成画布
  (4B)+ PREVIOUS 快照(4B)+ **16bpc 解码原始帧(8B=2 单位)**+ 转换
  后 ARGB32(4B),总闸=`(实际 fcTL 数 + 5) × canvasW × canvasH × 4B ≤
  512MB`;字节侧帧数据以 span 引用输入**零拷贝**、重组缓冲精确 reserve
  原位拼装(四审高1),峰值 = 输入(≤64MB)+ 单帧重组 PNG(≤64MB)
  ≈128MB,**单任务进程峰值硬上界 ≈640MB**。帧数取**实际遇到的 fcTL 数**
  (不信 acTL 声明;规范要求二者相等,不等即 invalid);1×1 子帧 fcTL
  无法绕过——计费按画布不按子帧;乘加全程 qint64 防溢出。
- IHDR 画布上限:≤ 32MP 且 canvasW/H ≤ 65535(画布 ≤128MB),分配前拒绝。
- 帧数上限:实际 fcTL 数 clamp 1024。
- **输入侧上限(一审高2 + 二审高2)**:整文件 ≤ 64MB;**读取前门禁在
  调用方**(worker 限量读 64MB+1 判超限,GUI 线程不构造整文件快照),
  decodeApng 内再判一次作纵深防御;块总数 ≤ 8192;单块 length ≤ 文件长;
  单帧重组 PNG 字节 ≤ 64MB。白名单辅助块仅 PLTE/tRNS(有界:≤768B/
  ≤256B),不复制任意辅助块——巨型 iCCP/百万零长块的放大攻击无立足点。
- **结构校验清单(二审中2 + 三审中1,规范级)**:fcTL/fdAT 序列号 0 起
  连续无重复无空洞;acTL 唯一且在首个 IDAT/fcTL/fdAT 前(fcTL/fdAT 先于
  acTL 拒绝);每个非默认帧至少一个 fdAT(空数据 fcTL/连续 fcTL 拒绝);
  孤立 fdAT 拒绝;dispose∈[0,2]、blend∈[0,1];结构A 首帧 fcTL 必须全
  画布零偏移;**必须有 IDAT**(纯 fdAT 拒);IEND 收尾且零长、其后无
  尾随数据;重复 IHDR/未知关键块拒绝;PLTE/tRNS 唯一且不得出现在任何帧
  数据之后(防「未来调色板影响过去帧」);IDAT 不得出现在 fdAT 之后。
- **源块 CRC 全覆盖(二审中6 + 三审中2)**:所有被消费或重封装的块
  (IHDR/acTL/fcTL/fdAT/IDAT/PLTE/tRNS/IEND)校验**源 CRC**——重组会
  生成新 CRC(「洗白」),Qt 永远看不到原始 CRC,不能指望解码失败兜底;
  被忽略且不进重组的未知辅助块不校验。CRC 表 magic-static 构造(三审
  中4:core API 不承诺单线程,手工哨兵是数据竞争)。
- **isApng 完整性(三审中3)**:首块必须 IHDR(len=13);acTL 须 len=8
  且 payload+CRC 完整且 CRC 正确才返回 true——裸块头不得触发异步解码任务。
- 子帧几何:fcTL 的 w/h/x/y 用 qint64 运算,越出画布即 invalid(规范要求)。
- 块长度/偏移:length 为 u32,累加偏移用 qint64 防溢出;fdAT<4 字节、块越
  出文件尾 → invalid。
- 解码委托 Qt:重组后的单帧 PNG 交 QImage::fromData,继承 Qt 的解压炸弹
  防护;fromData 失败 → invalid。(源块 CRC 全覆盖见上文清单,四审低2:
  「其余块由 Qt 兜底」旧口径作废——Qt 只见重组后的新 CRC。)
- **IDAT run 三相(四审中2)**:Before→In→After 显式相位,首个 IDAT 到达
  时一次性定结构 A/B;任何非 IDAT 块结束 run,之后再现 IDAT 即拒(非连续
  IDAT/「结构B 默认图后 fcTL 再接 IDAT」的归属混淆均堵死)。
- **PLTE/tRNS 校验(四审中4)**:唯一性用独立哨兵(零长块不得穿透);
  PLTE 长 3..768 且 3 的倍数、灰度色型禁;tRNS 按色型定长(灰 2/真彩 6/
  索引 ≤PLTE 条目数且须先有 PLTE),带 alpha 色型(4/6)禁。
- **字节侧零拷贝(四审高1)**:帧数据以 (offset,len) span 引用输入,
  不复制;重组缓冲按精确总长 reserve 后原位拼装(长度/类型/spans/CRC
  区间计算),无 makeChunk 整块临时副本、无扩容翻倍。

**播放调度(一审高3)与数值契约(二审中3)**
- 帧间隔钳最小值 kMinFrameDelayMs=20;单次 timeout 只推进一帧;0 延时/
  无限循环不得饿死事件循环(专项测试)。
- delay_den==0 按 100 解释(W3C 规范);delayMs=⌊1000·num/den⌋,0 合法
  且原样保留(钳制是播放端职责,解码端不失真);num_plays 为 u32,
  loopCount 超 INT_MAX 钳 INT_MAX,播放端按「剩余次数」递减计数不溢出。

**生命周期/竞态**
- Player parent 挂 ImageView,`setImage/setMovie/setFrameSequence/clearImage`
  任一入口先 stop 并析构旧播放体(对齐现 stopMovie 模式)。
- 切图/关窗时 QTimer 随 parent 析构,无悬挂回调。
- **异步解码世代闸(一审高2,失效点全集见 §3.1)**:APNG 全帧解码在
  worker;世代计数在 opened/loading/closed/error/编辑冻结处一律自增
  (MainWindow 析构亦取消在途任务,六审中3),完成回主
  线程时不匹配丢弃 + (size,mtime) 复核 + context 绑定;**每个失效点同时
  对 active 任务置取消旗标并清空 pending(四审中1:世代闸只挡安装,取消
  才释放资源)**;GUI 线程零全帧解码。取消检查点:块行走每迭代、预解析
  每块、每帧重组前、fromData 前后。
- 探测读头在 GUI 线程:gif=结构行走零解码**带 32MB 字节 + 256K 迭代双
  预算**(超限按静态,二审高5/三审高3);png/apng=块头 seek 行走带预算
  (≤64 块/4MB);webp=容器头。常规文件无可感知 IO,病态文件被预算闸截断。

**行为兼容**
- 单帧 GIF/静态 WebP/静态 PNG:路径与可编辑性零变化(片1 E2E 固化)。
- `.apng` 后缀但内容为普通 PNG:嗅探无 acTL → 静态路径(现状为 kAnimExts
  探测 supportsAnimation false → 静态,一致)。
- 前置巨型辅助块的合法 APNG 超嗅探预算 → 静态显示(已声明取舍,见 §3.3)。

## 7. 测试计划(离线化)

- **夹具全部内嵌字节数组或程序化组装**(先例 ImageViewAnimationTest::
  kAnimGifData;动画 WebP 由 Qt 编码静态帧后手工包装 ANIM/ANMF 容器):
  - 最小合法 APNG:1×1 两帧(白→黑),acTL+2×(fcTL+数据),手工构造
    (CRC 程序化计算,PNG 块 CRC 表 ~20 行)。
  - **组帧 oracle(一审中5)**:默认图不属动画的结构——全红默认图 +
    首动画帧仅覆盖右下 1×1(OVER+PREVIOUS):未覆盖区域必须透明(不得
    继承红),该帧后 PREVIOUS 按 BACKGROUND 清理;fcTL 在 IDAT 前的结构
    ——IDAT 即第 1 动画帧。
  - dispose/blend 矩阵夹具:2×2 画布 + 1×1 子帧偏移合成,断言像素真值。
  - 恶意夹具:acTL 帧数 2^31、acTL 声明数≠实际 fcTL 数、fcTL 越界、fdAT
    截断、块长度指向文件外、控制块坏 CRC、画布超 32MP、(帧数+5)×画布超
    峰值总闸、连续无数据 fcTL、孤立 fdAT、dispose=3、序列号乱序、
    num_plays=0xFFFFFFFF 钳制、取消旗标置位早退(二审中2/中3/高4);
    缺 IEND/尾随数据/无 IDAT/fcTL 前置/IDAT CRC 洗白/未知关键块/PLTE 后置
    (三审中1/中2);非连续 IDAT 归属混淆/零长 PLTE/色型 6 tRNS(四审
    中2/中4)。
  - GIF 探测夹具:多帧/单帧、帧前巨型 comment 扩展块、截断文件、裸 0x2C
    伪第二描述符、注入极小行走预算超限(二审中1/高5)。
- **播放调度测试(一审高3)**:0 延时 1024 帧夹具起播后事件循环仍可
  处理交互(计时器/单帧推进断言);有限循环停末帧。
- **MainWindow E2E**:offscreen;开图后等 opened 专属动作启用再断言
  (记忆 mainwindow-open-then-act-test-race,禁像素早退);动画起播断言用
  QTRY_ 等 frameChanged 计数 + **显示源像素随帧翻转**(证 ImageView 集成,
  一审低9),不依赖真实时钟精度;APNG 异步路径补世代用例三条(二审
  高1):解码中关档、解码中开新图(loading 未 opened)、解码中编辑冻结,
  均不得安装旧动画。QMovie invalid 回退分支不做 E2E(一审中8,无稳定
  注入点,保持防御性注释)。
- **稳定性**:新 E2E 本地 ×10 压测(记忆 qt-image-decode-pitfalls)。
- 全量门:提交前 `cmake --build`(全量)+ `ctest -C Release`(全量);
  ImageView.h 若加成员=改导出头,依赖 exe 全重编(记忆
  stale-exe-abi-after-header-change)。
