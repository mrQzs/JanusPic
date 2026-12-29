#include "ArchiveExtractor.h"

#include "CodecFileAdapters.h"
#include "ZipCentralDirectory.h"
#include "janus/core/CorePlatformRegistry.h"

#include <QCollator>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>
#include <QStringDecoder>

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>

namespace janus::core {

namespace {

// 压缩包魔数(设计 §2.2e:扩展名主判、libarchive 权威兜底,此处仅快速嗅探)。
bool magicIsArchive(const QByteArray& h) {
    if (h.size() < 6) return false;
    if (h.startsWith("PK\x03\x04") || h.startsWith("PK\x05\x06") ||
        h.startsWith("PK\x07\x08"))                                  // ZIP(含空/跨卷)
        return true;
    if (h.startsWith(QByteArray("7z\xBC\xAF\x27\x1C", 6)))           // 7z
        return true;
    if (h.startsWith("Rar!\x1A\x07"))                                // RAR v4/v5
        return true;
    return false;
}

}  // namespace

QStringList ArchiveExtractor::archiveExtensions() {
    return {QStringLiteral("zip"), QStringLiteral("cbz"),
            QStringLiteral("rar"), QStringLiteral("cbr"),
            QStringLiteral("7z"),  QStringLiteral("cb7")};
}

bool ArchiveExtractor::looksLikeArchive(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    if (archiveExtensions().contains(ext)) return true;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    return magicIsArchive(f.read(8));
}

ArchiveExtractor::ArchiveExtractor(QStringList imageExtensions, ArchiveBudget budget)
    : m_budget(budget) {
    m_imageExts.reserve(imageExtensions.size());
    for (const QString& e : imageExtensions) m_imageExts << e.toLower();
}

// -------- 文件名解码(设计 §6.7:utf8 → UTF-8 校验 → CP936/GBK → latin1)--------
QString ArchiveExtractor::decodePathname(const char* utf8OrNull, const char* rawBytesOrNull) {
    if (utf8OrNull && *utf8OrNull) {
        // libarchive 的 utf8 访问器已成功转换 → 采信；但排除 C locale 下将
        // 非 ASCII 原始字节按 Latin-1 逐字节放宽产生的伪 UTF-8，回退走原始字节解码。
        const QString s = QString::fromUtf8(utf8OrNull);
        const bool isLatin1Widening =
            rawBytesOrNull && *rawBytesOrNull &&
            s == QString::fromLatin1(rawBytesOrNull) &&
            std::any_of(rawBytesOrNull, rawBytesOrNull + std::strlen(rawBytesOrNull),
                        [](unsigned char c) { return c >= 0x80; });
        if (!s.isEmpty() && !isLatin1Widening) return s;
    }
    if (!rawBytesOrNull || !*rawBytesOrNull) return {};
    const QByteArray bytes(rawBytesOrNull);

    // UTF-8 合法性:Stateless 解码,遇非法序列置 hasError。
    QStringDecoder dec(QStringDecoder::Utf8,
                       QStringConverter::Flag::Stateless | QStringConverter::Flag::ConvertInvalidToNull);
    const QString asUtf8 = dec(bytes);
    if (!dec.hasError()) return asUtf8;

    if (const auto decoder = CorePlatformRegistry::charsetDecoder()) {
        const std::span<const uint8_t> rawSpan(
            reinterpret_cast<const uint8_t*>(bytes.constData()), size_t(bytes.size()));
        if (const auto decoded = decoder->decodeToUtf8(rawSpan, "GB18030")) {
            return QString::fromUtf8(decoded->data(), qsizetype(decoded->size()));
        }
    }
    // latin1 兜底(至少可落盘/显示,不丢字节)。
    return QString::fromLatin1(bytes);
}

// -------- Windows 安全落盘基名(设计 §2.2b/§6.1)--------
QString ArchiveExtractor::safeBaseName(const QString& decodedPath) {
    QString base = decodedPath;
    const int slash = std::max(base.lastIndexOf(QLatin1Char('/')),
                               base.lastIndexOf(QLatin1Char('\\')));
    if (slash >= 0) base = base.mid(slash + 1);

    QString out;
    out.reserve(base.size());
    for (const QChar c : base) {
        const ushort u = c.unicode();
        if (u < 0x20 || c == QLatin1Char('<') || c == QLatin1Char('>') ||
            c == QLatin1Char(':') || c == QLatin1Char('"') || c == QLatin1Char('/') ||
            c == QLatin1Char('\\') || c == QLatin1Char('|') || c == QLatin1Char('?') ||
            c == QLatin1Char('*'))
            out += QLatin1Char('_');
        else
            out += c;
    }
    // 去尾点/尾空格(Windows 不允许)。
    while (!out.isEmpty() &&
           (out.endsWith(QLatin1Char('.')) || out.endsWith(QLatin1Char(' '))))
        out.chop(1);
    // 截断(Codex 复核中10):**保留扩展名**、截 stem;不劈开代理对;截后再去尾
    // 点尾空格。逻辑索引前缀另占位,整名超 MAX_PATH 组件规避。
    constexpr int kMax = 80;
    if (out.size() > kMax) {
        const int dot = out.lastIndexOf(QLatin1Char('.'));
        QString ext = (dot > 0 && out.size() - dot <= 12) ? out.mid(dot) : QString();
        int stemMax = kMax - ext.size();
        if (stemMax < 1) { ext.clear(); stemMax = kMax; }
        QString stem = out.left(stemMax);
        if (!stem.isEmpty() && stem.back().isHighSurrogate()) stem.chop(1);   // 不劈代理对
        while (!stem.isEmpty() &&
               (stem.endsWith(QLatin1Char('.')) || stem.endsWith(QLatin1Char(' '))))
            stem.chop(1);
        out = stem + ext;
    }
    if (out.isEmpty()) out = QStringLiteral("img");
    return out;
}

// -------- 单趟融合抽取(设计 §2.2c/§3.1;含 Codex 片0/1 复核修正)--------
// destDir 契约:须为**已存在的独占空目录**(会话临时目录满足);_raw_ 用 NewOnly
// 写,finalize 用序号名——不共享目录、不覆盖既有(复核中9)。
ArchiveOpenStatus ArchiveExtractor::extractAll(const QString& archivePath,
                                               const QString& destDir,
                                               const ExtractHooks& hooks,
                                               QVector<ArchiveEntry>& outEntries) {
    outEntries.clear();

    QElapsedTimer timer;
    timer.start();
    const auto nowMs = [&]() -> qint64 {
        return hooks.nowMs ? hooks.nowMs() : timer.elapsed();
    };
    const qint64 startMs = nowMs();
    const auto overTime  = [&]() { return (nowMs() - startMs) > m_budget.maxElapsedMs; };
    const auto cancelled = [&]() { return hooks.shouldCancel && hooks.shouldCancel(); };

    m_summary = {};
    // 归档文件不存在 → IoError(复核低14:区别于 NotAnArchive)。
    if (!QFileInfo::exists(archivePath)) return ArchiveOpenStatus::IoError;

    // 落盘前可用空间预检(设计 §6.5)。
    const qint64 freeB = hooks.freeBytes ? hooks.freeBytes(destDir)
                                         : QStorageInfo(destDir).bytesAvailable();
    if (freeB >= 0 && quint64(freeB) < m_budget.minFreeDiskBytes)
        return ArchiveOpenStatus::DiskFull;

    // Batch 3 (P1-A): Standard Store/Deflate ZIP/CBZ fast path — <1 ms EOCD
    // index + upfront natural sort + multi-core direct materialization (zero
    // _raw_<N> intermediates and zero QFile::rename syscalls). Encrypted,
    // non-Store/Deflate (LZMA/BZip2/Zstd), 7z/RAR, or truncated archives
    // seamlessly fall back to the authoritative libarchive path below.
    {
        ArchiveScanSummary zipSummary;
        ArchiveOpenStatus zipStatus = ArchiveOpenStatus::Ok;
        if (ZipCentralDirectory::tryExtractAll(
                archivePath, destDir, m_imageExts, m_budget, hooks, startMs,
                outEntries, zipSummary, zipStatus) == ZipExtractOutcome::Handled) {
            m_summary = zipSummary;
            return zipStatus;
        }
        outEntries.clear();
        m_summary = {};
    }

    struct ArchiveFileStream {
        QFile file;
        char buffer[1 << 16]{};
    };
    auto fileStream = std::make_unique<ArchiveFileStream>();

    struct archive* a = archive_read_new();
    if (!a) return ArchiveOpenStatus::IoError;
    // RAII:任何路径(含回调抛异常)都 archive_read_free(复核中12)。
    struct ReadGuard { struct archive* p; ~ReadGuard() { if (p) archive_read_free(p); } } guard{a};
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);

    const QByteArray encodedPath = QFile::encodeName(archivePath);
    const bool pureAscii = !encodedPath.isEmpty()
        && std::all_of(encodedPath.cbegin(), encodedPath.cend(),
                       [](unsigned char c) { return c < 0x80; });
    if (pureAscii) {
        if (archive_read_open_filename(a, encodedPath.constData(), 1 << 16) != ARCHIVE_OK)
            return ArchiveOpenStatus::NotAnArchive;
    } else {
        fileStream->file.setFileName(archivePath);
        archive_read_set_open_callback(
            a, [](struct archive*, void* data) -> int {
                auto* s = static_cast<ArchiveFileStream*>(data);
                return s->file.open(QIODevice::ReadOnly) ? ARCHIVE_OK : ARCHIVE_FATAL;
            });
        archive_read_set_read_callback(
            a, [](struct archive*, void* data, const void** buff) -> la_ssize_t {
                auto* s = static_cast<ArchiveFileStream*>(data);
                *buff = s->buffer;
                return static_cast<la_ssize_t>(s->file.read(s->buffer, sizeof(s->buffer)));
            });
        archive_read_set_seek_callback(
            a, [](struct archive*, void* data, la_int64_t offset, int whence) -> la_int64_t {
                auto* s = static_cast<ArchiveFileStream*>(data);
                qint64 target = 0;
                if (whence == SEEK_SET) target = offset;
                else if (whence == SEEK_CUR) target = s->file.pos() + offset;
                else if (whence == SEEK_END) target = s->file.size() + offset;
                else return ARCHIVE_FATAL;
                if (target < 0 || !s->file.seek(target)) return ARCHIVE_FATAL;
                return static_cast<la_int64_t>(s->file.pos());
            });
        archive_read_set_skip_callback(
            a, [](struct archive*, void* data, la_int64_t request) -> la_int64_t {
                if (request <= 0) return 0;
                auto* s = static_cast<ArchiveFileStream*>(data);
                const qint64 cur = s->file.pos();
                const qint64 size = s->file.size();
                if (cur < 0 || cur >= size) return 0;
                const qint64 step = std::min<qint64>(static_cast<qint64>(request), size - cur);
                const qint64 target = cur + step;
                if (target <= cur || !s->file.seek(target)) return 0;
                return static_cast<la_int64_t>(target - cur);
            });
        archive_read_set_close_callback(
            a, [](struct archive*, void* data) -> int {
                auto* s = static_cast<ArchiveFileStream*>(data);
                s->file.close();
                return ARCHIVE_OK;
            });
        archive_read_set_callback_data(a, fileStream.get());
        if (archive_read_open1(a) != ARCHIVE_OK)
            return ArchiveOpenStatus::NotAnArchive;
    }

    quint64 totalWritten = 0;
    int     physIdx      = 0;
    int     entryCount   = 0;
    bool    anyEncrypted = false;
    bool    corrupt      = false;                          // 坏档/截断(保留已抽完好条目)
    ArchiveOpenStatus policyAbort = ArchiveOpenStatus::Ok; // 取消/预算/磁盘满 → 丢弃全部

    const auto inputOver = [&]() {                         // 输入侧预算(复核高2)
        return quint64(archive_filter_bytes(a, -1)) > m_budget.maxInputBytes;
    };
    // 丢弃当前条目数据(替代 archive_read_data_skip,复核高3:逐块可中断)。
    // 返回 0=EOF 正常;1=policyAbort 已置;2=数据错误(坏档)。
    const auto drainData = [&]() -> int {
        const void* b; size_t l; la_int64_t o; int rc;
        while ((rc = archive_read_data_block(a, &b, &l, &o)) == ARCHIVE_OK) {
            if (cancelled()) { policyAbort = ArchiveOpenStatus::Cancelled;      return 1; }
            if (overTime())  { policyAbort = ArchiveOpenStatus::BudgetExceeded; return 1; }
            if (inputOver()) { policyAbort = ArchiveOpenStatus::BudgetExceeded; return 1; }
        }
        return rc == ARCHIVE_EOF ? 0 : 2;
    };
    // 跳过当前条目 + 处置 drain 结果;返回 true=须 break 外层循环。
    const auto skipCurrent = [&]() -> bool {
        const int d = drainData();
        if (d == 1) return true;                    // policyAbort
        if (d == 2) {
            corrupt = true;
            if (!m_summary.brokenAt) m_summary.brokenAt = entryCount;
            return true;
        }
        return false;
    };

    struct archive_entry* e = nullptr;
    int r;
    while ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
        if (cancelled())  { policyAbort = ArchiveOpenStatus::Cancelled;      break; }
        if (overTime())   { policyAbort = ArchiveOpenStatus::BudgetExceeded; break; }
        if (inputOver())  { policyAbort = ArchiveOpenStatus::BudgetExceeded; break; }
        if (++entryCount > m_budget.maxEntryCount) {
            policyAbort = ArchiveOpenStatus::BudgetExceeded; break;
        }

        // 仅普通文件 + 非硬链接(复核中7:硬链接常仍 AE_IFREG,身份在 hardlink);
        // 跳目录/符号/硬链接/设备/FIFO(设计 §6.3)。
        const char* hardlink = archive_entry_hardlink(e);
        if (archive_entry_filetype(e) != AE_IFREG || (hardlink && *hardlink)) {
            if (archive_entry_filetype(e) == AE_IFDIR) ++m_summary.folders;
            if (skipCurrent()) break;
            continue;
        }
        // 加密条目:记录并跳过(§6.3 状态机末端判定)。
        if (archive_entry_is_encrypted(e)) {
            anyEncrypted = true;
            if (skipCurrent()) break;
            continue;
        }

        const QString displayPath =
            decodePathname(archive_entry_pathname_utf8(e), archive_entry_pathname(e));
        const QString suffix = QFileInfo(displayPath).suffix().toLower();
        if (suffix.isEmpty() || !m_imageExts.contains(suffix)) {
            ++m_summary.otherFiles;
            if (skipCurrent()) break;
            continue;
        }

        const quint64 declared =
            archive_entry_size_is_set(e) ? quint64(archive_entry_size(e)) : 0;
        const qint64 mtimeSecs =
            archive_entry_mtime_is_set(e) ? qint64(archive_entry_mtime(e)) : 0;
        if (declared > m_budget.maxEntryBytes) { policyAbort = ArchiveOpenStatus::BudgetExceeded; break; }

        // 写物理序唯一名 _raw_<physIdx>.<suffix>(内部路径永不参与,§6.1)。NewOnly:
        // 目标须不存在(复核中9:防覆盖既有/跟随链接)。
        const QString tempPath =
            QDir(destDir).absoluteFilePath(QStringLiteral("_raw_%1.%2").arg(physIdx).arg(suffix));
        QFile f(tempPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            policyAbort = ArchiveOpenStatus::IoError; break;
        }

        quint64 entryEnd = 0;                 // 逻辑末尾 off+len(= 文件大小,含稀疏洞)
        bool    entryOk  = true;
        const void* buf = nullptr;
        size_t      len = 0;
        la_int64_t  off = 0;
        int rr;
        while ((rr = archive_read_data_block(a, &buf, &len, &off)) == ARCHIVE_OK) {
            if (cancelled())  { policyAbort = ArchiveOpenStatus::Cancelled;      entryOk = false; break; }
            if (overTime())   { policyAbort = ArchiveOpenStatus::BudgetExceeded; entryOk = false; break; }
            if (inputOver())  { policyAbort = ArchiveOpenStatus::BudgetExceeded; entryOk = false; break; }
            const quint64 blockEnd = quint64(off) + len;
            // 预算**写前**硬检查(复核中8:不先落再判)。
            if (blockEnd > m_budget.maxEntryBytes ||
                totalWritten + len > m_budget.maxSessionBytes) {
                policyAbort = ArchiveOpenStatus::BudgetExceeded; entryOk = false; break;
            }
            if (hooks.faultBeforeWrite && hooks.faultBeforeWrite(physIdx, qint64(entryEnd))) {
                policyAbort = ArchiveOpenStatus::DiskFull; entryOk = false; break;   // 测试注入
            }
            // 稀疏条目:按逻辑偏移落盘,间隙由 OS 零填充(复核中6)。
            if (!f.seek(off)) { policyAbort = ArchiveOpenStatus::DiskFull; entryOk = false; break; }
            if (f.write(static_cast<const char*>(buf), qint64(len)) != qint64(len)) {
                policyAbort = ArchiveOpenStatus::DiskFull; entryOk = false; break;
            }
            totalWritten += len;
            entryEnd = blockEnd;
        }
        if (entryOk && rr != ARCHIVE_EOF) {   // 数据阶段坏档
            corrupt = true;
            entryOk = false;
            if (!m_summary.brokenAt) m_summary.brokenAt = entryCount;
        }

        f.close();
        if (!entryOk) { f.remove(); break; }   // 半档不发布(设计 §6.6),删之

        QString normalizedSortKey = displayPath;
        normalizedSortKey.replace(QLatin1Char('\\'), QLatin1Char('/'));

        ArchiveEntry ent;
        ent.displayPath  = displayPath;
        ent.sortKey      = std::move(normalizedSortKey);
        ent.suffix       = suffix;
        ent.declaredSize = declared;
        ent.actualSize   = entryEnd;
        ent.tempFilePath = tempPath;
        ent.mtimeSecs    = mtimeSecs;
        ent.state        = EntryState::Materialized;
        outEntries.append(ent);
        if (hooks.onEntryReady) hooks.onEntryReady(ent);
        ++physIdx;
    }
    if (r != ARCHIVE_OK && r != ARCHIVE_EOF && policyAbort == ArchiveOpenStatus::Ok) {
        corrupt = true;   // 头读取错误(截断/坏档):坏在下一个条目
        if (!m_summary.brokenAt) m_summary.brokenAt = entryCount + 1;
    }
    m_summary.entries = entryCount;

    // 加密状态机(设计 §6.3):综合逐条 is_encrypted、has_encrypted_entries、错误文本。
    const int encQuery = archive_read_has_encrypted_entries(a);   // >=0 计数 / -1 未知 / -2 不支持
    bool encrypted = anyEncrypted || encQuery > 0;
    if (corrupt) {
        const char* es = archive_error_string(a);
        const QString err = es ? QString::fromUtf8(es) : QString();
        if (err.contains(QStringLiteral("passphrase"), Qt::CaseInsensitive) ||
            err.contains(QStringLiteral("password"), Qt::CaseInsensitive) ||
            err.contains(QStringLiteral("encrypt"), Qt::CaseInsensitive))
            encrypted = true;
    }
    // guard 于函数返回时 archive_read_free(RAII)。

    // 策略中止(取消/预算/磁盘满):丢弃全部临时(含已发布),不留半成品。
    if (policyAbort != ArchiveOpenStatus::Ok) {
        for (const ArchiveEntry& en : outEntries) QFile::remove(en.tempFilePath);
        outEntries.clear();
        return policyAbort;
    }

    // 坏档/截断:**保留已抽完好条目**(复核高4:此前统一清理误删),尽力展示可读页;
    // 完全无图才据因返状态。混合加密(有图+加密页)返 Ok 展示可读页(v1 取舍,
    // 逐页加密提示为 UI 后续)。
    if (!outEntries.isEmpty()) return ArchiveOpenStatus::Ok;
    if (encrypted)             return ArchiveOpenStatus::Encrypted;
    if (corrupt)               return ArchiveOpenStatus::Corrupt;
    if (entryCount == 0)       return ArchiveOpenStatus::Empty;
    return ArchiveOpenStatus::NoImages;
}

// -------- 完成后:自然序排序 + 逻辑索引重命名(设计 §2.2b 阶段2)--------
void ArchiveExtractor::finalizeNaturalOrder(QVector<ArchiveEntry>& entries) {
    const QCollator collator = detail::makeNaturalCollator();
    // stable_sort:等价键(重复/仅大小写异/collator 判等)保持物理序,ID 稳定
    //(复核低15;入参 outEntries 为物理抽取序)。
    std::stable_sort(entries.begin(), entries.end(),
                     [&collator](const ArchiveEntry& x, const ArchiveEntry& y) {
                         return collator.compare(x.sortKey, y.sortKey) < 0;
                     });

    for (int i = 0; i < entries.size(); ++i) {
        ArchiveEntry& en = entries[i];
        en.id = i;
        const QFileInfo fi(en.tempFilePath);
        const QString finalName =
            QStringLiteral("%1_%2").arg(i, 5, 10, QLatin1Char('0')).arg(safeBaseName(en.displayPath));
        const QString finalPath = fi.absoluteDir().absoluteFilePath(finalName);
        if (finalPath == en.tempFilePath) continue;
        QFile::remove(finalPath);                   // 极少:目标已存在(重复名)先清
        if (QFile::rename(en.tempFilePath, finalPath))
            en.tempFilePath = finalPath;            // 失败则保留 _raw_ 名,不致命
    }
}

}  // namespace janus::core
