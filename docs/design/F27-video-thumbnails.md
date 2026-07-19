# F27 视频缩略图实现设计(规划 P42)

状态:设计稿 v3(一审 3高6中3低 + 二审 1高4中 全采纳,三审中) · 2026-07-19
(功能沿称「视频首帧缩略图」,**交付语义为「系统代表帧缩略图」**——见
§2-T1-H2:Shell 接口不承诺时间点,与资源管理器同帧,用户预期一致。)
规模预估:⭐⭐ / 2–3 天 · 外壳角色:浏览窗管线扩展
设计视觉稿:`design_handoff_januspic/dc/JanusPic 视频缩略图.dc.html`
(注:差距清单曾标【规划 P41】,核对规划原文实为 **P42** 视频首帧缩略图
插件;P41 是 DDS/TGA。本文以 P42 为准并沿差距清单的 Shell API 路线修订。)

## 1. 背景与目标

规划 P42:对 .mp4/.mov/.mkv/.avi 提取首帧缩略图,在缩略图面板与图片混合
显示;不播放视频;支持读取时长/编码信息。差距清单修订:弃 FFmpeg
(体积+LGPL 合规成本)走 **Windows Shell API 零依赖**路线。

现状核实(2026-07-19):全仓零视频代码。可复用底座:

- 浏览窗管线(F21 刚整备):`BrowseModel`(Kind 矩阵
  Folder/Image/Raw/Gif/Archive/ArchiveDir + 异步 scan worker〔扩展名集
  GUI 线程快照下发〕+ 分组/排序/搜索视图管线)、`ThumbnailLoader`
  (QThreadPool + 在飞去重 + 代际守卫)、`ThumbnailGridView`(虚拟化自绘
  格:星标/评分角标先例)、`BrowseDetailsView`(列表)、`FileInfoPanel`
  (信息面板)、`FileBrowserWindow::d->activate`(激活按 Kind 分流的唯一
  收敛点)。
- COM 调用级 RAII:`core::wic::ComCallGuard`(R1/T6.1 定稿:调用栈上
  配对 MTA 初始化,零 TLS/loader-lock 风险)——**在 core/src 私有层**,
  同层新类可直用。
- `SegmentedControl`(过滤分段 UI)、状态栏计数模式。

### 目标(本轮交付)

1. **视频缩略图(系统代表帧)**:`core::VideoThumbnailer`——
   `IShellItemImageFactory::GetImage(SIIGBF_THUMBNAILONLY|BIGGERSIZEOK)`
   (系统缩略图管线,含 thumbcache 缓存与系统解码器)提取,HBITMAP→QImage
   手转(Qt6 无 QtWin);同一次 COM 行程顺带 `IPropertyStore` 读元数据
   (时长/宽高/帧率/码率,逐字段有效位)。
2. **浏览窗混排**:BrowseModel 认领视频扩展名(Kind::Video),网格/列表与
   图片混合显示;网格视频格 = 首帧 + 中心播放圆钮 + 左上分辨率徽标
   (4K/1440p/1080p/720p/高度p)+ 右下时长角标(m:ss);列表行 = 小缩略
   +播放圆 + 时长列;信息面板视频字段(类型/时长/分辨率/帧率/码率/大小)。
3. **全部|图片|视频三段过滤**(设计稿工具栏):BrowseModel 视图级过滤
   (不重扫,文件夹恒显);状态栏「N 项 · M 段视频」。
4. **双击外呼**:激活分流 Kind::Video → 系统默认播放器
   (`QDesktopServices::openUrl` 本地文件),看图窗不接视频。
5. **优雅降级**:系统无该格式解码器(典型 .mkv 未装扩展)→ 缩略图失败格
   画视频占位(图标+暗底),元数据缺失徽标不画——**不空白不报错**。

### 非目标

- **内嵌播放/悬停预览播放**:规划 P63 播放器另议;本轮纯静态首帧。
- **hover 多帧 scrub**(设计稿有):需按时间点逐帧解码 = FFmpeg/MF
  SourceReader 路线的能力,Shell 单帧接口给不了;砍,视觉稿该交互标注
  降级(hover 仅描边,与图片格一致)。
- **FFmpeg 引入**:体积/LGPL 成本,规划建议已弃;`.mkv` 等系统无解码器
  格式如实降级为占位(用户装 HEVC/AV1 扩展或 K-Lite 后自然可用)。
- **看图窗打开视频**:文档会话/编辑链全按静态图设计,不掺视频。
- **视频文件操作差异化**(删除/重命名等浏览窗既有操作对视频文件同样
  生效,无需特判——按路径操作,不碰解码)。
- **缩略图时间点选择**(取 N 秒处帧):Shell 接口不暴露 seek;首帧即可
  (实际 shell 对视频取的是系统缩略图,通常非纯黑首帧,体验已达标)。

## 2. 方案与取舍

### T1 提帧引擎:Shell IShellItemImageFactory(选) vs FFmpeg vs MF SourceReader 自解

- **FFmpeg**:通吃全格式,但 +数十 MB 体积、LGPL 动态链接合规链(随附
  源码要约/替换机制)、安全面(自带 demuxer 全家);差距清单已裁定弃。
- **MF SourceReader 自解**:系统解码器同源,但自写 demux/采样循环/色彩
  转换 ~300 行,还绕过 shell thumbcache(每次真解码);收益仅「可控时间
  点」——非目标。淘汰。
- **IShellItemImageFactory(推荐)**:与资源管理器同一条缩略图管线——
  thumbcache 命中即毫秒级返回,未命中由 shell 调系统解码器生成并落缓存;
  解码器覆盖面 = 用户系统实况(H.264/HEVC〔装扩展后〕/AV1〔扩展〕);
  零新依赖零合规负担。
- **旗标 = `SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK`**(一审 H1):不加
  THUMBNAILONLY 时官方语义是「无缩略图则返回**类型图标**且仍 S_OK」——
  无法从 HRESULT/位图外观区分真帧与胶片图标,降级矩阵会被图标假成功
  绕过。THUMBNAILONLY 下拿不到真缩略图即失败,失败画自有占位。不加
  `SIIGBF_INCACHEONLY`(未命中也要现场生成)。
- **「首帧」语义修订**(一审 H2):`GetImage` 只承诺「代表该 item 的系统
  缩略图」,不暴露时间点/seek——处理器可选关键帧/嵌入封面/缓存代表帧。
  产品语义定为**「系统代表帧」**(与资源管理器同帧,用户预期一致);
  信息面板不再展示「首帧 @ 00:00」字段;严格首帧需 MF SourceReader 自解,
  为非目标。
- **线程模型(一审权威结论采纳)**:`SHCreateItemFromParsingName`/`GetImage`
  官方契约无 STA 要求,GetImage 明确要求未缓存提取放后台线程——**MTA 主
  路径成立**(对象同线程创建/使用/释放,不跨线程传递)。但微软另有说明:
  个别缺封送注册的第三方 Shell 扩展在 MTA 可能 `E_NOINTERFACE`/
  `RPC_E_WRONG_THREAD`——**加单次 STA 重试**:MTA 调用失败且 HRESULT ∈
  封送类 → 起临时 `std::thread`(`CoInitializeEx(APARTMENTTHREADED)`)同步
  重试一次后 join(~25 行;非封送类失败不重试直接走降级)。
  **地基真机实证**(2026-07-19,`tests/fixtures/video/probe-shellthumb.cpp`
  留档,THUMBNAILONLY 版):MTA 工作线程对 tiny.mp4 全链 S_OK——
  **128×96 原始宽高比真缩略图**(RESIZETOFIT 旧版返回的 256×256 方图即
  疑似图标,H1 修正后消失)、`PKEY_Media_Duration`=266ms(8帧@30fps
  精确)、尺寸精确;**文本改名 fake.mp4:GetImage=0x8004B200
  (WTS_E_FAILEDEXTRACTION)、属性=0x8007000D 双失败**——icon fallback
  被挡、降级矩阵闭合的双向真值。单机实证不外推「所有第三方处理器支持
  MTA」(一审 M1),STA 重试即其兜底,真机清单含第三方处理器场景。

### T2 元数据:IPropertyStore 系统属性(选) vs MF 属性 vs 自解析容器

`SHGetPropertyStoreFromParsingName`(GPS_DEFAULT)读
`PKEY_Media_Duration`(100ns 单位)/`PKEY_Video_FrameWidth/FrameHeight`/
`PKEY_Video_FrameRate`(千分之一 fps)/`PKEY_Video_EncodingBitrate`。
系统属性处理器与缩略图处理器同生态:有解码器则两者都在,缺则一起缺
(降级一致)。自解析 mp4 box 只盖一种容器,淘汰;MF 属性=多初始化一套
运行时,淘汰。音轨/编码器名(交接稿有)PKEY 跨容器不稳,**砍**(信息
面板字段:类型/时长/分辨率/帧率/码率/大小/修改时间)。

### T3 归属层:core::VideoThumbnailer(选) vs ui 自拷 ComCallGuard

`ComCallGuard` 是 core/src 私有(WicRuntime,非导出)——ui 层用不到符号。
新类放 **core**(`core/include/janus/core/VideoThumbnailer.h` 导出 +
core/src 实现),与 WicImageSource 同栖直用 guard;测试链 janus-core 即测。
**不是 IImageSource、不进 registry**:视频不是图像源,进 registry 会让
打开对话框/看图窗把 .mp4 当图收(目标 4 明确不接)。ui 自拷 guard 淘汰
(重复易漂移)。接口:

```cpp
// core/include/janus/core/VideoThumbnailer.h(JANUS_CORE_API;非 Win stub)
struct VideoMeta {                 // 元数据(旁表/信号/面板共用,字段各带哨兵)
    qint64  durationMs      = -1;  // -1 = 未知
    QSize   dimensions;            // 无效 = 未知
    int     frameRateMilli  = 0;   // 千分之一 fps;0 = 未知
    qint64  bitrateBps      = 0;   // 0 = 未知
    bool    valid           = false;   // 属性 store 打开成功
};
struct VideoThumbnail {
    QImage    frame;               // 空 = 提帧失败(meta 仍可能有效)
    VideoMeta meta;
    bool      thumbnailOk = false;
    long      hresult     = 0;     // 失败分类依据(§2-T7:终态/暂态)
};
class JANUS_CORE_API VideoThumbnailer {
public:
    // 线程安全(调用级 ComCallGuard,MTA 主路径 + 封送类失败单次 STA 重试,
    // §2-T1);edgePx 为期望最长边;THUMBNAILONLY 语义(拿不到真缩略图即败)。
    static VideoThumbnail extract(const QString& filePath, int edgePx);
    // 认领扩展名(大写无点):MP4/MOV/M4V/MKV/AVI/WEBM/WMV/MPG/MPEG/TS/3GP。
    static const QSet<QString>& videoExtensionsUpper();
    static QString resolutionLabel(const QSize& dim);   // 纯函数:4K/1080p/…
    static QString formatDuration(qint64 ms);           // 纯函数:m:ss / h:mm:ss
    static bool isPermanentFailure(long hresult);       // 纯函数:§2-T7 分类
};
```
HBITMAP→QImage(一审 M6 契约):`GetObject`+`GetDIBits`(32bpp BI_RGB,
`biHeight = -abs(h)` 自顶向下官方约定),**全部 GDI 返回值检查**;
`GetDIBits` 的 32bpp 高字节**不保证有效 alpha**——收成 ARGB32 后扫描:
alpha 全零 → 逐像素置 255(RGB32 实义,防「非空 QImage 绘制全透明」的
假绿);否则按预乘语义转 `Format_ARGB32_Premultiplied`。深拷贝后
`DeleteObject` 断开 GDI。

### T4 元数据权威模型:旁表单一真源 + 全字段通路(一审 H3 重构)

网格徽标要逐条目时长/分辨率。扫描期逐文件开 IPropertyStore = 大目录扫描
从毫秒级劣化到秒级,淘汰;独立元数据 worker = 第三条在飞管线,淘汰。
**时机 = 缩略图行程顺带**(worker 一次 COM 行程返回帧+元数据)。

**数据通路修正**(H3:v1 的「Entry 加 durationMs」有两层复制陷阱——
权威集合 `m_images` 与视图读取的 `m_groups` 是**值拷贝**,回补只改一处
必失同步;且 v1 信号只带 duration+dim,面板承诺的帧率/码率没有通路):

- 定义完整 `VideoMeta { qint64 durationMs=-1; QSize dimensions;
  int frameRateMilli=0; qint64 bitrateBps=0; bool valid=false; }`
  (字段各自哨兵值即有效位)。
- **BrowseModel 持旁表 `QHash<QString, VideoMeta> m_videoMeta` 作唯一
  真源**,Entry **不扩字段**(绕开双层拷贝失同步);消费方(网格徽标/
  列表时长列/信息面板)经 `videoMetaFor(path)` 现查旁表。
- 回投链:loader `videoMetaReady(path, VideoMeta)` → 模型
  `applyVideoMeta`(GUI 线程写旁表)→ 发 `entryMetaUpdated(path)` →
  网格局部重绘该格、**列表更新该行时长列、信息面板当前焦点路径匹配时
  重新 showEntry**(三消费者全接线,片4/5 验收项)。
- **焦点兜底请求**:信息面板/列表焦点落在视频且旁表无记录 → 窗口层补发
  requestVideo(不依赖「格子曾可视」;虚拟化网格只为可视格请求,焦点可
  经键盘落在未渲染行)。
- **清空边界 = 源切换,不是 model reset**(二审高1):`reset` 信号由
  排序/分组/搜索等纯视图重建同样触发(BrowseModel.cpp:217/226/235)——
  挂 reset 会让切个排序就丢掉唯一元数据真源、失败绘制态被清而队列负缓存
  仍在(视图恢复无路)。BrowseModel 已有 `m_sourceEpoch`(F21:任一源
  切换入口 ++)——**新信号 `sourceChanged()`** 在 epoch 递增处发
  (setDirectory/enterArchive/leaveArchive);旁表、网格 `m_videoFailed`、
  窗口对队列的 `invalidate()` **全部只挂 sourceChanged**;`applyVideoMeta`
  回投时校验 path 仍属当前源集合,不属丢弃。

### T5 加载分流:窗口级共享 VideoThumbQueue(一审 M2 重构) vs ThumbnailLoader 双池

v1「ThumbnailLoader 内加第二池」被 M2 否决:**浏览窗为网格与详情视图各建
一个 ThumbnailLoader**(拆分是有意的——两视图 clearPending 互不推进代际),
双池方案会复制成两实例 = 视频并发实际 4、同路径跨实例重复烧 Shell、无
跨视图去重;而简单共享一个 loader 又破坏既有拆分动机。

**新独立类 `VideoThumbQueue`(ui/src,进程级惰性单例挂 qApp)**:
- 视频专用池(maxThreadCount 2,防系统解码器并发过载)+ 自有 in-flight
  去重(**键 = path**,两视图同路径请求天然合并;二审中2:**提取尺寸
  全局固定 `kFixedExtractEdge = 256`**——网格 cell 上限 260、详情行 48px
  由消费方降采样,尺寸不进请求键,消除「小图先飞大图被并」的合并错帧)
  + 自有代际(**仅源切换时** `invalidate()` 推进——视图切换不清)。
- **单实例归属**(二审中1):代际推进者必须唯一——**进程最多一个
  FileBrowserWindow 是既有装配契约**(main.cpp 懒建单实例;F14 驻留
  `browser.reset()` 后重建为先亡后生,无并存),队列构造处断言强制;
  未来多窗需求出现时引 client token 隔离(成文后续,本轮不做)。
- 信号:`thumbReady(path, QImage)` / `videoMetaReady(path, VideoMeta)` /
  `thumbFailed(path, bool permanent)` / `retryEligible(path)`;网格/详情
  各自连接消费(路径不在本视图即忽略,与 ready 既有消费模式一致)。
- **冷却到期主动触发**(二审中3):失败恒可见的条目没有滚动/重绘就永远
  停在占位——队列维护**单定时器**指向最近到期时刻,到期扫描冷却表发
  `retryEligible(path)`,可见视图收到后对仍可见条目重新 request。
- 生命周期(一审 M4/二审中4 定版):Shell 同步调用**不可取消**(COM 无
  标准调用级取消,ICancelMethodCalls 需处理器配合不可依赖)——
  **浏览窗析构零等待**(不触队列析构,回投经 queued 到已亡 receiver 自动
  丢弃);**qApp 退出时队列析构:清空排队任务(pool clear)后等待至多
  两个已在执行的 Shell 调用结束**(池并发 2,墙钟取决于最慢者;卡死
  处理器场景为极端残余风险,成文,crash 兜底已有)。

### T6 过滤:BrowseModel::setKindFilter 视图级(选) vs 窗口层过滤

窗口层过滤破坏「BrowseModel 是唯一数据源」不变量(网格/列表/信息面板/
状态栏四消费者要各自过滤),淘汰。模型加
`enum class KindFilter { All, Images, Videos }` + `setKindFilter()`——
`rebuildGroups()` 时对文件条目按 kind 过滤(**文件夹/压缩包恒显**,设计稿
语义:过滤的是内容类型不是导航结构);不重扫;搜索/分组/排序管线正交
复用。

**归档快照与请求/有效双态**(一审 M5):归档内无视频(压缩包管线只抽
图),过滤分段归档态禁用。模型区分 `requestedKindFilter`(用户选择,
持久)与 `effectiveKindFilter`(归档模式恒 All——归档条目全是图片,All
即 Images 语义,不隐藏任何归档图);**`ViewSnapshot` 纳入 kindFilter**
(Disk→Archive 快照、退出恢复,与既有 sort/group/search 同机制)——
「Videos 过滤下进压缩包」不空视图、退出后 Videos 过滤如实恢复。

**计数口径表**(一审 M5:视频并入 `m_images` 集合〔命名历史沿用,注释
成文〕后旧实现 `size()` 会把视频计为图片):
| 接口 | 口径 | 实现 |
|---|---|---|
| `totalImages()` | 仅 Kind::Image/Raw/Gif | 按 kind 计数(不再 size()) |
| `totalVideos()`(新) | 仅 Kind::Video | 按 kind 计数 |
| `totalBytes()` | **仅图片字节**(口径不变) | 按 kind 过滤求和 |
| 状态栏 | 「N 项 · M 段视频」 | N=图片+视频,M=totalVideos |

### T7 降级矩阵(无解码器/损坏文件)

| 场景 | 缩略图 | 元数据 | 呈现 |
|---|---|---|---|
| 正常(有解码器) | ✓ | ✓ | 首帧+播放圆+双徽标 |
| 无缩略处理器(.mkv 未装扩展) | ✗ | 多半✗ | 占位格(暗底+大视频图标)+播放圆;无徽标 |
| 属性在缩略缺(罕见) | ✗ | ✓ | 占位格+双徽标 |
| 损坏/伪装(.txt 改名 .mp4) | ✗ | ✗ | 占位格;双击仍外呼(系统播放器自报错,不替它判) |

**失败分类**(一审 M3:一律终态会把网络盘暂断/文件锁/处理器临时故障
永久占位):按 HRESULT 分两类——
- **终态**(无处理器/不支持格式:`WTS_E_FAILEDEXTRACTION`(0x8004B200,
  fake.mp4 实测值)/`E_NOTIMPL`/`HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED)`
  及封送类重试后仍败):本目录生命周期内不再请求,`thumbFailed(path,
  permanent=true)` → 网格占位集。
- **暂态**(其余:IO/网络/E_FAIL 泛/资源不足):**60s 冷却**——记
  `failedUntil[path]` 时间戳;`thumbFailed(path, false)` 网格先画占位;
  到期由队列单定时器发 `retryEligible(path)`(二审中3,恒可见条目也能
  恢复),视图对仍可见条目重新 request。
- 失败键随**源切换**代际清空(二审高1:不是 model reset);占位是
  **绘制态**而非缓存像素,同界清空。

### T8 测试夹具:MF SinkWriter 自举工具生成微型 mp4 落库(选) vs 不真测 vs 引 ffmpeg

真 .mp4 夹具无法手撸(H.264 码流非文本可拼),又不能引 ffmpeg。仓里已有
`build/make-tiff.cpp`/`make-pictest.cpp` 自举工具先例——同法写
`tests/fixtures/video/make-mp4.cpp`(Media Foundation SinkWriter,系统自带
H.264 **编码器** MFT,~120 行:128×96 纯色 8 帧 @30fps ≈ 2KB mp4),
生成物 `tiny.mp4` **提交入库**(工具同仓存档可再生;二进制夹具先例:
tests fixtures 已有真图样张)。**方案已实证**:工具已写并真跑,
`tiny.mp4`(1741 字节)已生成且被 shell 缩略图/属性管线正确消费
(见 §2-T1 探针结果)——设计定稿即片0 完成。
**再生环境注**(一审 L1):H.264 编码器 MFT 在标准 Win10/11 客户端均在,
**N 版**默认无 MF 需另装 Media Feature Pack——夹具已落库且工具不入构建
图,日常构建零影响,仅「任意机器可再生」需此前提(成文即可)。
**QSKIP 探测独立化**(一审 L2):环境能力门 = 对**已知好的 jpg 夹具**做
THUMBNAILONLY 提取(shell 对 jpg 必有处理器)——jpg 成功而 mp4 失败 =
真回归必红;jpg 也失败 = 环境缺 shell 能力才 QSKIP。不用同一调用一肩双判。测试矩阵另盖:不存在路径/文本改名假 mp4
优雅失败/扩展名集合/纯函数(resolutionLabel/formatDuration)。
**环境前提**:IShellItemImageFactory 需交互桌面会话——本机 ctest 在桌面
会话内跑,满足;若未来 CI 无桌面,该测试标记按环境跳过(`QSKIP`,
探测 GetImage 对已知好样张返回 E_FAIL 系)。

### T9 双击外呼:QDesktopServices::openUrl(选) vs ShellExecuteW 直调

`openUrl(QUrl::fromLocalFile(path))` 即 shell 关联打开(默认播放器),
跨 Qt 抽象无需直调;路径来自模型扫描结果(受控本地文件,无注入面)。
失败(无关联)shell 自弹「打开方式」,不代管。

## 3. 关键接口与类边界

- **core**:`VideoThumbnailer`(§2-T3,可测核心;纯函数
  resolutionLabel/formatDuration/isPermanentFailure 离线穷举)。
- **BrowseModel**(ui/src):`Kind::Video`;scan 收 `videoExtUpper` 快照
  (GUI 线程取自 `VideoThumbnailer::videoExtensionsUpper`,与 image/archive
  集同法下发);`setKindFilter`(requested/effective 双态,快照纳入,
  §2-T6)/`totalVideos`/计数口径表落地;**元数据旁表**
  `applyVideoMeta(path, VideoMeta)`(回投校验 path 属当前源)/
  `videoMetaFor(path)`/`entryMetaUpdated(path)`(§2-T4,Entry 不扩字段);
  **新信号 `sourceChanged()`**(sourceEpoch 递增处发);旁表只随
  sourceChanged 清(二审高1)。
- **VideoThumbQueue**(ui/src 新类,§2-T5):进程级惰性单例(挂 qApp),
  池 2 线程 + path 去重(提取尺寸固定 256)+ 源代际 invalidate + 冷却
  单定时器 retryEligible;信号 thumbReady/videoMetaReady/
  thumbFailed(permanent)/retryEligible;失败分类(§2-T7);qApp 退出析构
  清排队+等至多两个在执行调用,浏览窗析构零等待。ThumbnailLoader
  **零改动**。
- **ThumbnailGridView**(ui/src):视频格绘制(播放圆/分辨率徽/时长角/
  占位态,256 源图降采样);请求分流(Entry.kind==Video →
  VideoThumbQueue);占位集 `m_videoFailed`(挂 sourceChanged 清,非
  reset);徽标数据现查模型旁表;retryEligible 对可见条目重发请求。
- **BrowseDetailsView**(ui/src):时长列(视频 mono 强调色,图片 —)+
  行内播放小圆。
- **FileInfoPanel**(ui/src):视频字段组(§2-T2 字段清单)。
- **FileBrowserWindow**(ui/src Impl):工具栏三段 `SegmentedControl`
  (全部|图片|视频,归档模式禁用)→ `setKindFilter`;`d->activate` 加
  `Kind::Video` 分支(openUrl 外呼);状态栏计数「N 项 · M 段视频」。

## 4. 分片计划(每片可独立提交,TDD)

- **片0 夹具自举**:`make-mp4.cpp`(MF SinkWriter)生成 `tiny.mp4` 落库
  (工具+产物同提交;无 MF 编码器环境的构建不受影响——工具不入构建图,
  一次性手跑)。
- **片1 core::VideoThumbnailer**:提帧+元数据+纯函数 + 测试(tiny.mp4 真
  提帧断言非空/尺寸;时长≈已知值容差;假 mp4/不存在优雅失败;标签/
  时长格式矩阵;QSKIP 探测缺桌面环境)。
- **片2 BrowseModel 扩展**:Kind::Video 认领/KindFilter 双态+快照/
  totalVideos+计数口径/元数据旁表+sourceChanged 信号 + 测试(真目录夹具
  混排扫描/过滤矩阵〔文件夹恒显/归档双态快照恢复〕/计数口径逐项/旁表
  回补与**排序/搜索 reset 不清、源切换才清**(二审高1 指定回归)/回投
  异源丢弃)。
- **片3 VideoThumbQueue + 网格呈现**:共享队列(path 去重固定 256/源代际/
  失败分类+冷却单定时器 retryEligible/qApp 退出析构契约)+
  ThumbnailGridView 视频格四要素+占位态+请求分流 + 测试(offscreen:
  队列对 tiny.mp4 真提帧回投/同路径双请求合并/permanent 与冷却语义
  〔冷却缩秒测试缝+retryEligible 到期发射〕/invalidate 代际丢弃;网格
  徽标绘制态查旁表/占位集随 sourceChanged 清而排序 reset 不清)。
- **片4 列表 + 信息面板 + 状态栏**:BrowseDetailsView 时长列、
  FileInfoPanel 视频字段、状态栏计数 + 测试。
- **片5 接通 + E2E**:过滤分段 UI(requested/effective 双态)、激活外呼
  (openUrl 经可注入回调测试化,真呼真机验)、焦点元数据兜底请求、
  列表行/信息面板随 entryMetaUpdated 刷新接线。E2E(FileBrowserWindow
  真目录混排:视频条目现于网格/双击视频不发 openImageRequested 而走外呼
  回调/过滤切换条目数变化/**Videos 过滤下进出压缩包不空视图且过滤恢复**
  (一审 M5)/焦点未渲染视频行仍获元数据/状态栏「N 项 · M 段视频」)。

## 5. 测试计划(离线化缝)

- 纯函数(resolutionLabel/formatDuration/扩展名集)全离线穷举。
- 真提帧走 `tiny.mp4` 夹具(桌面会话内 ctest;缺桌面 QSKIP 探测)。
- BrowseModel:QTemporaryDir 真文件(空 .mp4 触发认领——扫描只看扩展名,
  不开解码);过滤/计数/回补全离线。
- 网格/列表/面板:offscreen + 注入(loader 假件或真 loader 假路径 failed
  路径);绘制态经 forTest 查询(占位集/徽标数据),不做像素断言。
- 外呼:`FileBrowserWindow` 注入 `std::function<void(QString)>` 外呼回调
  (缺省 = openUrl;测试注入捕获)——先例 availability probe(F14)。
- E2E 不依赖系统解码器:E2E 只断言管线行为(条目/分流/信号),提帧真值
  在片1 的夹具测试;真 4K 视频/装扩展的 .mkv 入真机清单。

## 6. 风险与安全

1. **COM 生命周期**:调用级 `ComCallGuard`(T6.1 定稿契约)——池线程每次
   调用配对,零 TLS;`SHCreateItemFromParsingName`/`GetImage`/属性读全在
   guard 作用域内;GDI 句柄(HBITMAP)取毕即 `DeleteObject`(泄漏面)。
2. **解码器缺失稳态**:视频失败不重试(§2-T7),防滚动反复烧 COM;占位
   为绘制态不进像素缓存。
3. **大目录扫描性能**:扫描零 COM(仅扩展名认领),元数据随缩略图按需
   (虚拟化=只可视格);现有扫描路径行为零变化。
4. **thumbcache 陈旧**:文件被覆写后 shell 按 mtime 自失效,不自管;极端
   陈旧显示旧帧,刷新目录(重扫)即触发 shell 重查,可接受。
5. **HBITMAP 转换**:预乘 alpha 语义按 Premultiplied 收;GetDIBits 负高度
   自顶向下约定;转换后立即深拷贝断开 GDI 内存。
6. **外呼安全**:仅本地文件 QUrl::fromLocalFile(路径来自受控扫描),不
   拼接命令行,无注入面;不判断文件真伪(系统播放器自报错)。
7. **归档模式正交**:压缩包管线只抽图(ArchiveExtractor 扩展名集不含
   视频),归档内不会出现 Kind::Video;过滤分段归档态禁用 + requested/
   effective 双态 + 快照恢复(§2-T6)。
8. **超长路径**(一审 L3):app 无 longPathAware manifest,Shell 对
   >260/长 UNC 路径可能创建 item 失败而 Qt 扫描成功——条目可见、缩略图/
   元数据走**占位降级**(天然路径:SHCreateItem 失败=暂态失败类);测试
   一条 >260 路径断言优雅占位不崩;manifest 全 app 面改动列后续,不随本
   功能夹带。
9. **ABI**:core 新增导出头 `VideoThumbnailer.h` → 依赖 core 的 exe 全
   重编(全量构建质量门,记忆 stale-exe-abi-after-header-change)。

## 7. 与既有子系统交互面(审查清单)

- IImageSourceRegistry:**零改动**(视频不进 registry,打开对话框/看图窗
  行为不变)。
- ArchiveExtractor/ArchiveBrowseSession:零改动(视频非抽取对象)。
- ThumbnailModel(看图窗底部缩略条):零改动(其数据源是
  navigator->entries()=图片目录,不含视频)。
- 目录导航(IDirectoryNavigator):零改动——看图窗翻页仍只在图片间;
  浏览窗视频条目不进 navigator。
- FileInfoPanel 星标/评分:视频条目同样可收藏/评分?——收藏面板与
  CullStore 按路径存,技术上无碍;**首版视频条目隐藏星标/评分交互**
  (语义留待 F28 标签系统统一),信息面板只读字段。
