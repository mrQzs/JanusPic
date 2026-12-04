#pragma once

// F21(规划P44)片1:压缩包直读的纯核心抽取器——libarchive 封装。
// dll 私有类(同 DirectoryNavigator,不导出 JANUS_CORE_API);测试直接编入本 .cpp。
// 单趟融合抽取(设计 §2.2c/§3.1):一次 archive_read 打开,逐条 next_header →
// 判类型/加密 → 图片则 data_block 循环写 _raw_<N> 临时文件(逐块查取消/预算/写错)、
// 非图 data_skip;solid 只解压一遍。内部 pathname 永不用于构造写盘路径(zip-slip
// 结构性消除,设计 §6.1);完成后 finalizeNaturalOrder 排自然序 + 安全名重命名。

#include "janus/core/janus_core_export.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace janus::core {

enum class EntryState { Listed, Materialized, Failed };

// 逻辑条目(设计 §3.1):枚举/物化态与排序键分离,不等同于落盘路径。
struct ArchiveEntry {
    int      id           = -1;    // 逻辑自然序索引(finalizeNaturalOrder 后填)
    QString  displayPath;          // 解码后压缩包内相对路径(显示/排序,§6.7)
    QString  sortKey;              // 自然排序键(= displayPath)
    QString  suffix;               // 解码名后缀(小写;registry 路由 + 图片判定)
    quint64  declaredSize = 0;     // archive_entry_size(size_is_set 才可信)
    quint64  actualSize   = 0;     // 实际逐块累计写入字节
    QString  tempFilePath;         // 物化后真实绝对路径
    qint64   mtimeSecs    = 0;     // 原始条目 mtime(F21 浏览器片1 additive;0=未知)
    EntryState state      = EntryState::Listed;
};

enum class ArchiveOpenStatus {
    Ok, Cancelled, NotAnArchive, Encrypted, Corrupt, Empty, NoImages,
    BudgetExceeded, DiskFull, IoError
};

// B8-04 错误页的细节:读了多少条目、坏在第几个、除可显示的图片外还有多少文件 / 文件夹。
struct ArchiveScanSummary {
    int entries    = 0;   // 读到的条目数(含文件夹与非图片)
    int brokenAt   = 0;   // 坏档:读到第几个条目时数据中断(从 1 数;0 = 没坏)
    int otherFiles = 0;   // 不是可显示图片的普通文件
    int folders    = 0;
};

// 抽取预算(设计 §6.2:防解压炸弹/无界输入;逐块兜底,以实际写入/输入为准)。
struct ArchiveBudget {
    quint64 maxEntryBytes    = 512ull * 1024 * 1024;         // 单条解压上限
    quint64 maxSessionBytes  = 2ull  * 1024 * 1024 * 1024;   // 会话解压总量
    quint64 maxInputBytes    = 8ull  * 1024 * 1024 * 1024;   // 消费压缩输入总量(solid 前置数据防护)
    int     maxEntryCount    = 20000;                        // **全部**条目数(非仅图片)
    int     maxElapsedMs     = 120000;                       // 抽取墙钟上限
    quint64 minFreeDiskBytes = 1ull  * 1024 * 1024 * 1024;   // 落盘前可用空间安全余量
};

// 测试缝(设计 §4 片1/§5:离线验逐块取消、写失败、时钟/空间预算)。全空=生产路径。
struct ExtractHooks {
    std::function<bool()>                    shouldCancel;     // 每 data block 前查;true→Cancelled
    std::function<void(const ArchiveEntry&)> onEntryReady;     // 每条物化即回调(仅进度)
    // 测试注入:在第 idx 条已写 writtenSoFar 字节时返回 true → 模拟写失败(DiskFull)。
    std::function<bool(int idx, qint64 writtenSoFar)> faultBeforeWrite;
    std::function<qint64()>                   nowMs;           // 测试时钟(空=QElapsedTimer)
    std::function<qint64(const QString& dir)>  freeBytes;      // 测试可用空间(空=QStorageInfo)
};

class JANUS_CORE_API ArchiveExtractor {
public:
    // 快速探测(扩展名 + 魔数,不解压):供 openPath 分流。
    static bool        looksLikeArchive(const QString& path);
    static QStringList archiveExtensions();   // {zip,cbz,rar,cbr,7z,cb7}

    explicit ArchiveExtractor(QStringList imageExtensions, ArchiveBudget budget = {});

    // 单趟融合抽取图片条目到 destDir(须已存在)。物理序返回 outEntries(_raw_<N>
    // 临时名、EntryState::Materialized)。安全:跳非普通文件/加密条目;逐块查
    // 取消/预算/写错,越界即中止、删半档。
    ArchiveOpenStatus extractAll(const QString& archivePath, const QString& destDir,
                                 const ExtractHooks& hooks, QVector<ArchiveEntry>& outEntries);

    // 完成后:按 displayPath 自然名序(QCollator numeric)排序、分配 id、同目录
    // 重命名 _raw_<N> → <5位零填充 id>_<安全基名>.<ext>(设计 §2.2b 阶段2)。
    // 重命名失败(极少)保留原 _raw_ 名并置 id,不致命。
    static void finalizeNaturalOrder(QVector<ArchiveEntry>& entries);

    // 上一次 extractAll 的条目统计(错误页写「读到第 N 个条目时数据中断」等)。
    const ArchiveScanSummary& lastSummary() const { return m_summary; }

    // 解码压缩包内条目名 → UTF-8 QString(utf8 访问器 → UTF-8 校验 → CP936/GBK →
    // latin1 兜底,设计 §6.7)。暴露供测。参数为原始字节 + 可选 utf8 访问器结果。
    static QString decodePathname(const char* utf8OrNull, const char* rawBytesOrNull);

    // 由解码名生成 Windows 安全落盘基名(去目录、非法字符替换、去尾点尾空格、
    // 截断;空→"img")。暴露供测(设计 §2.2b/§6.1)。
    static QString safeBaseName(const QString& decodedPath);

private:
    QStringList   m_imageExts;   // 小写,不含点
    ArchiveBudget m_budget;
    ArchiveScanSummary m_summary;
};

}  // namespace janus::core
