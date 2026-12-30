#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>
#include <QString>
#include <QStringList>

#include <optional>

namespace janus::core {

class JANUS_CORE_API IDocumentSession {
public:
    virtual ~IDocumentSession();

    virtual bool    open(const QString& filePath) = 0;
    virtual void    close() = 0;

    virtual bool    isOpen() const noexcept = 0;
    virtual QString currentPath() const = 0;
    virtual QImage  currentImage() const = 0;

    // 后台预解码给定路径到帧缓存（不改变当前文档、不发事件）。追加式保持 ABI。
    virtual void    prefetch(const QStringList& paths) = 0;

    // 运行时调整预读缓存预算（总字节 / 单帧上限字节）。追加式保持 ABI。
    virtual void    setCacheBudget(qint64 maxBytes, qint64 maxEntryBytes) = 0;

    // --- ABI：新虚函数仅允许追加在末尾 ---
    // 丢弃某路径的缓存帧（文件被重写/外部修改后调用；之后 close+open 强制重解码）。
    virtual void    invalidate(const QString& filePath) = 0;

    // A6:解码线程池上限(当前图+预读并发)。实现方钳 1..16(编程接口
    // 宽松防误配);设置页 UI 有意只暴露 1..8(保守,超 8 对图片解码
    // 收益趋零)。MainWindow 启动时按 perf/decodeThreads 应用。
    virtual void    setDecodeThreads(int n) = 0;

    // --- R1/T2.3(尾插×3,ABI 方向:host 新+插件旧安全;插件新+host 旧
    //     由 manifest ABI 版本把关)---
    // 显示视口物理像素提示(viewport×DPR):解码按 ≥2× 该尺寸降采样,
    // 空 = 永远全尺寸(向后兼容)。UI 在启动/resize/DPR 变化时喂。
    virtual void    setViewportHint(const QSize& physicalPx) = 0;
    // 当前帧是否为降采样帧。**契约:显示帧可能为降采样——像素级消费
    // (导出/编辑/打印)须经 UI 层 ensure-full 通道或先查本标志;绕行
    // 直取 currentImage() 不保证全尺寸。**
    virtual bool    currentIsDownscaled() const = 0;
    // 异步全尺寸重解码当前图:完成经既有 opened 事件替换帧并覆盖缓存
    // (此后同帧命中直接复用,内存交 LRU——设计 §1 取舍)。
    virtual void    requestFullResolution() = 0;
    // R1/T2.4:同步全尺寸解码当前图(GUI 线程直调解码内核,绕线程池)。
    // ensure-full 通道专用:编辑/导出是重操作,忙光标下同步全解可接受
    // (异步 ensure 引入重入/事件泵复杂度,设计 §6.4 取舍)。成功即覆盖
    // 缓存与会话帧但**不发事件**(调用方自行更新视图/撤销基态);失败
    // 返回空帧且不动现态。
    virtual QImage  decodeCurrentFullSync() = 0;

    // --- T8:多页文档(尾插×3,ABI 方向同 R1/T2.3 规约:host 新+插件旧
    //     安全;插件新+host 旧由 manifest ABI 版本把关)---
    // 当前文档总页数(未开/单页 = 1;opened 后有效,pending 期报旧值)。
    virtual int     pageCount() const = 0;
    // 当前已提交页(0-based;**成功才提交**——翻页 pending 期与
    // currentImage() 一致地报旧页,opened 回投原子切换,设计 T8 §2.1)。
    virtual int     currentPage() const = 0;
    // 翻页:钳 [0, pageCount),受理即返,走异步解码管线(缓存命中则同步
    // 完成)。完成发 kDocumentOpened(payload 带 page/pageCount);页级
    // 失败发 kDocumentError(payload 带 page)且停留旧页。存在 pending
    // 时任何调用(含目标==已提交页)都是新导航(自增代际软取消旧任务);
    // 仅「无 pending 且目标==当前页」静默 no-op。
    virtual void    setCurrentPage(int page) = 0;

    // --- 片9:缓存用量(尾插×2,设置页用量条,仅 ui 消费)---
    // 解码帧缓存当前占用/预算(字节,只读快照)。尾插不 bump 插件 ABI:
    // 插件既不实现本接口也不调用这两个方法,内核↔插件契约未扩展(对照
    // T8:彼时新方法被插件侧消费才 bump manifest ABI)。
    virtual qint64  cacheUsedBytes() const = 0;
    virtual qint64  cacheBudgetBytes() const = 0;

    // GUI-thread state stamp. Advances synchronously on navigation intent,
    // close, and decoded-frame/error commits (including same-path reopen).
    // Editor consumers must compare this too: queued UI events can lag behind.
    virtual quint64 stateRevision() const = 0;

    // Optional worker/cache-precomputed transparency verdict for currentImage().
    // Appended at tail with default nullopt so existing mocks/plugins keep compatibility.
    virtual std::optional<bool> currentHasNonOpaqueAlpha() const { return std::nullopt; }
};

// EventBus topics emitted by the default document session implementation.
namespace topics {
inline constexpr auto kDocumentOpened  = "document.opened";   // payload: {"path": QString}
inline constexpr auto kDocumentLoading = "document.loading";  // payload: {"path": QString}
inline constexpr auto kDocumentClosed  = "document.closed";
inline constexpr auto kDocumentError   = "document.error";    // payload: {"path": QString, "message": QString}

// 当前浏览目录的内容发生变化（外部增删/重命名后 UI 已 refresh）。空 payload。
inline constexpr auto kDirectoryChanged = "directory.changed";

// T9.2:setCurrent 的后台目录扫描完成(navigator 发布;扫描中同步
// refresh() 达成同等真值时亦同步发布——事件负责排水 pending 多图动作/
// 邻居预读,设计 T9 §2.2)。payload: {"dirPath": QString,
// "generation": qulonglong, "currentStillExists": bool,
// "seedWasDirectory": bool}(目录 seed 完成后由 MainWindow 开首图)。
inline constexpr auto kDirectoryScanCompleted = "directory.scanCompleted";

// v1.1.0 EOCD instant archive first-page preview: published on the GUI thread
// while full archive extraction is still running in the background so the
// viewer can present Page 0 in < 15 ms without waiting for full disk extraction.
inline constexpr auto kArchiveFirstPageReady = "directory.archiveFirstPageReady";

// 请求全屏放映指定路径列表(收藏夹「放映收藏」/浏览器「放映选中」等
// 跨层入口发布,MainWindow 订阅并起 SlideshowWindow)。
// payload: {"paths": QStringList, "startIndex": int(可选,默认 0)}
inline constexpr auto kSlideshowRequested = "slideshow.requested";

// 请求对当前显示图弹出安全另存为(编辑对话框「应用并另存为…」发布,
// MainWindow 订阅并走既有另存为流程)。payload: {"editorVersion": EditorVersion}，
// 排队期间版本变更则丢弃，避免另存为被错误转移到后打开的图片。
inline constexpr auto kSaveAsRequested = "save-as.requested";

// B9-09 请求用指定文件打开批量处理(文件浏览「批量处理…」发布,批处理插件订阅)。
// payload: {"paths": QStringList(选中的图), "folderPaths": QStringList(同文件夹全部图),
//           "folderName": QString}
inline constexpr auto kBatchRequested = "batch.requested";

// B2-10 后台任务进度(批量处理发布;MainWindow 订阅:运行中切换模式时说明任务没被打断,
// 状态栏跟着进度)。每张开始时与结束时各发一次。payload: {"title": QString(任务名),
// "commandId": QString(「查看任务」触发它), "running": bool, "done": int, "total": int,
// "current": QString(正在处理的文件名), "etaSeconds": int(未知为 -1)}
inline constexpr auto kTaskProgress = "task.progress";
}  // namespace topics

}  // namespace janus::core
