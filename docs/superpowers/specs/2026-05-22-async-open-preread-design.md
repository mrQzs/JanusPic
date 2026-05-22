# 异步打开 + 翻页预读（切片 3a）实现设计

> 状态：设计已在对话中评审通过（2026-05-22）
> 前序：切片1 浏览闭环、切片2 缩略图条
> 范围：内核「浏览」域 —— 当前图异步打开 + 预读相邻帧（拆分自“鸟瞰图/文件监控/预读”三连的第 1 个）

---

## 1. 背景与目标

`DocumentSession::open` 当前在 **GUI 线程同步解码**，打开/翻页大图（尤其 TIF）会卡住界面。本切片：
- **当前图异步打开**：`open()` 立即返回，界面显示“加载中…”占位，后台解码完再显示——首次打开也不阻塞。
- **翻页预读**：打开第 N 张后，后台解码 N±1 缓存好；←/→ 翻到已预读的邻居**瞬间显示**。

## 2. 范围

### In
- `DocumentSession` 改异步（`QObject` + `QThreadPool` 后台解码）
- 新 `FrameCache`（线程安全 LRU，按字节封顶）
- `IDocumentSession::prefetch(QStringList)` + 新事件 `document.loading`
- `ImageView` 加载占位；`MainWindow` 接入加载态 + 预读触发

### Out（后续/不做）
当前图解码本身提速、libtiff 大图直驱（切片#1）、鸟瞰图 / 文件监控（后续小切片）、占位改进度条/低清预览。

## 3. 关键设计决策

| 决策 | 选择 | 理由 |
|---|---|---|
| D1 异步 | `DocumentSession` 多继承 `QObject` + `IDocumentSession`，自带 `QThreadPool` | 当前图不阻塞 GUI；worker 经队列连接回 GUI 线程 |
| D2 陈旧结果 | **按路径匹配**（非 generation 计数器） | 完成时 `path==m_currentPath` 才发 `opened`；连翻 A→B→C 时 A/B 结果只入缓存不刷界面 |
| D3 缓存 | `FrameCache` 线程安全 LRU，**按字节封顶**（默认 512MB） | 全分辨率图很大，按字节淘汰防爆内存 |
| D4 预读触发 | `MainWindow` 在 `opened` 后由 `entries()`+`index()` 算邻居，调 `document()->prefetch()` | 导航信息在 UI 侧；core 不依赖 navigator |

## 4. 组件与接口

### 4.1 core — 新增 `FrameCache`（`core/src`，纯存储，线程安全）
```cpp
class FrameCache {
public:
    explicit FrameCache(qint64 maxBytes = 512LL * 1024 * 1024);
    QImage get(const QString& path) const;      // 不存在返回 null
    void   put(const QString& path, const QImage& img);
    bool   contains(const QString& path) const;
    void   clear();
private:
    mutable QMutex                 m_mutex;
    QCache<QString, QImage>        m_cache;      // cost = sizeInBytes/1024 (KB)，maxCost = maxBytes/1024
};
```
- `put` 以 `new QImage(img)` 插入，cost 取 KB；`get` 锁内取 `*object`。`QImage` 隐式共享、跨线程拷贝安全。

### 4.2 core — `DocumentSession` 重做为异步
```cpp
class DocumentSession final : public QObject, public IDocumentSession {
    Q_OBJECT
public:
    DocumentSession(IImageSourceRegistry*, janus::plugin::IEventBus*, janus::base::ILogger*);
    ~DocumentSession() override;                 // m_pool.clear()+waitForDone()

    bool    open(const QString& path) override;  // 受理即返回 true（不再表示解码成败）
    void    close() override;
    bool    isOpen() const noexcept override { return !m_currentPath.isEmpty(); }
    QString currentPath() const override { return m_currentPath; }
    QImage  currentImage() const override { return m_currentImage; }   // 加载中为 null
    void    prefetch(const QStringList& paths) override;               // 新增

private:
    void    requestDecode(const QString& path);  // 缓存/在飞去重后提交 worker
    void    onFrameReady(const QString& path, const QImage& img);      // GUI 线程
    QImage  decode(const QString& path) const;   // worker 安全：走 registry

    IImageSourceRegistry*     m_registry;
    janus::plugin::IEventBus* m_bus;
    janus::base::ILogger*     m_logger;
    QString                   m_currentPath;
    QImage                    m_currentImage;
    FrameCache                m_cache;
    QThreadPool               m_pool;
    QSet<QString>             m_inFlight;         // 仅 GUI 线程访问
};
```
**open(path)**：`m_currentPath=path`；命中 `m_cache` → `m_currentImage=img` + 发 `document.opened{path}`；否则 `m_currentImage=QImage()` + 发 `document.loading{path}` + `requestDecode(path)`。空路径/无 registry 返回 false。
**requestDecode(path)**：若 `m_cache.contains` 或 `m_inFlight.contains` 则返回；否则 `m_inFlight.insert`，`m_pool.start([..]{ QImage img=decode(path); QMetaObject::invokeMethod(this,[..]{ onFrameReady(path,img); },Qt::QueuedConnection); })`。
**onFrameReady(path,img)**：`m_inFlight.remove(path)`；`!img.isNull()` → `m_cache.put`；若 `path==m_currentPath`：成功 → `m_currentImage=img` + 发 `opened{path}`；失败 → 发 `error{path,"decode failed"}`。否则静默（预读/陈旧）。
**prefetch(paths)**：对每个 `requestDecode(path)`（不改 `m_currentPath`、不发事件）。

### 4.3 接口 / 事件
- `IDocumentSession` 末尾追加 `virtual void prefetch(const QStringList& paths) = 0;`
- `IDocumentSession.h` topics 增 `inline constexpr auto kDocumentLoading = "document.loading";  // payload {"path"}`

### 4.4 ui — `ImageView`
- 加 `void setPlaceholder(const QString& text);`：清空 pixmap、在场景居中显示一段文字（用于“加载中…”）。`setImage` 时清除占位。

### 4.5 ui — `MainWindow`
- `wireBusSubscriptions` 增订阅 `document.loading`。
- `onDocumentEvent`：
  - `loading` → `m_view->setPlaceholder("加载中…")` + 状态栏 `正在加载: name`。
  - `opened` → 原逻辑（setImage / recent / title / updateStatus / syncThumbnails）**之后**：算邻居 `prev=entries[(idx-1+n)%n]`、`next=entries[(idx+1)%n]`，`m_ctx->document()->prefetch({prev,next})`（去重、跳过空）。
- `openPath/openCurrent` 逻辑不变；解码失败现在统一走 `document.error` → 状态栏（不再弹框）。

## 5. 数据流
←/→ → `nav->next()` → `doc->open(path)`：命中预读 → 瞬间 `opened`；未命中 → `loading` 占位 + 后台解码 → `opened` → 视图更新 + 预读新邻居。

## 6. 并发 / 边界
- 陈旧：`onFrameReady` 仅当 `path==m_currentPath` 才刷界面；连翻只显示最后一张。
- 在飞去重 `m_inFlight`（仅 GUI 线程）。
- 解码失败：当前图 → `document.error`（状态栏）；预读 → 静默。
- 单文件夹/单图：邻居环绕，prefetch 自身或空，去重后无副作用。
- 超大图：`FrameCache` 按字节淘汰，预读可能在用前被淘汰（可接受；彻底解决靠后续金字塔渲染器）。
- `close()`：清 `m_currentPath/m_currentImage`，发 `document.closed`。

## 7. 测试
- `FrameCache`：Qt Test（put/get/contains/clear、超字节上限触发淘汰）。
- `DocumentSession` 异步：Qt Test（QCoreApplication + EventBus 订阅；开真实 PNG → `QTRY` 等 `document.opened` 且 `currentImage()` 非空；先 `prefetch` 再 `open` 同一路径应**同步命中**即刻 opened）。
- `MainWindow` 加载占位 = 手动验收。

## 8. 受影响文件
**新增**：`core/include/janus/core/FrameCache.h`、`core/src/FrameCache.cpp`；`tests/FrameCacheTest.cpp`、`tests/DocumentSessionTest.cpp`
**修改**：`core/include/janus/core/IDocumentSession.h`（+prefetch、+loading topic）、`core/src/DocumentSession.{h,cpp}`（异步重做）、`core/CMakeLists.txt`、`ui/src/ImageView.{h,cpp}`（+setPlaceholder）、`ui/src/MainWindow.cpp`（loading 订阅 + 预读）、`tests/CMakeLists.txt`

## 9. 验收标准
1. 打开大图：界面**先显示“加载中…”不卡**，解码完显示图。
2. ←/→ 翻页：翻到**已预读的邻居瞬间显示**（无加载闪烁）；快速连翻最终停在正确的最后一张。
3. 解码失败的图：状态栏报错、不崩、不卡。
4. 长时间浏览内存不无限涨（FrameCache 按字节淘汰）。
5. `FrameCache`、`DocumentSession` 单测通过；既有测试不回归。
6. 构建绿；缩略图条/插件加载不受影响。
