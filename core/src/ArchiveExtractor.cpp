#include "ArchiveExtractor.h"

#include <QCollator>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QStorageInfo>
#include <QStringDecoder>

#include <archive.h>
#include <archive_entry.h>

#ifdef _WIN32
#  include <windows.h>
#endif

#include <algorithm>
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
        // libarchive 的 utf8 访问器已成功转换 → 采信。
        const QString s = QString::fromUtf8(utf8OrNull);
        if (!s.isEmpty()) return s;
    }
    if (!rawBytesOrNull || !*rawBytesOrNull) return {};
    const QByteArray bytes(rawBytesOrNull);

    // UTF-8 合法性:Stateless 解码,遇非法序列置 hasError。
    QStringDecoder dec(QStringDecoder::Utf8,
                       QStringConverter::Flag::Stateless | QStringConverter::Flag::ConvertInvalidToNull);
    const QString asUtf8 = dec(bytes);
    if (!dec.hasError()) return asUtf8;

#ifdef _WIN32
    // CP936/GBK(简中压缩包主流)——MB_ERR_INVALID_CHARS 使非 GBK 序列失败回落。
    const int wlen = MultiByteToWideChar(936, MB_ERR_INVALID_CHARS,
                                         bytes.constData(), bytes.size(), nullptr, 0);
    if (wlen > 0) {
        std::wstring w(static_cast<size_t>(wlen), L'\0');
        MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, bytes.constData(), bytes.size(),
                            w.data(), wlen);
        return QString::fromWCharArray(w.data(), wlen);
    }
#endif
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
    // 截断(逻辑索引前缀另占位;整名超 MAX_PATH 组件规避)。
    if (out.size() > 80) out = out.left(80);
    if (out.isEmpty()) out = QStringLiteral("img");
    return out;
}

// -------- 单趟融合抽取(设计 §2.2c/§3.1)--------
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
    const auto overTime = [&]() {
        return (nowMs() - startMs) > m_budget.maxElapsedMs;
    };
    const auto cancelled = [&]() { return hooks.shouldCancel && hooks.shouldCancel(); };

    // 落盘前可用空间预检(设计 §6.5)。
    const qint64 freeB = hooks.freeBytes ? hooks.freeBytes(destDir)
                                         : QStorageInfo(destDir).bytesAvailable();
    if (freeB >= 0 && quint64(freeB) < m_budget.minFreeDiskBytes) return ArchiveOpenStatus::DiskFull;

    struct archive* a = archive_read_new();
    if (!a) return ArchiveOpenStatus::IoError;
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);

    const std::wstring wpath = archivePath.toStdWString();
    if (archive_read_open_filename_w(a, wpath.c_str(), 1 << 16) != ARCHIVE_OK) {
        archive_read_free(a);
        return ArchiveOpenStatus::NotAnArchive;
    }

    quint64 totalWritten = 0;
    int     physIdx      = 0;
    int     entryCount   = 0;
    bool    anyEncrypted = false;
    ArchiveOpenStatus abort = ArchiveOpenStatus::Ok;   // 非 Ok = 中途致命中止

    struct archive_entry* e = nullptr;
    int r;
    while ((r = archive_read_next_header(a, &e)) == ARCHIVE_OK) {
        if (cancelled())  { abort = ArchiveOpenStatus::Cancelled;      break; }
        if (overTime())   { abort = ArchiveOpenStatus::BudgetExceeded; break; }
        if (++entryCount > m_budget.maxEntryCount) { abort = ArchiveOpenStatus::BudgetExceeded; break; }
        if (quint64(archive_filter_bytes(a, -1)) > m_budget.maxInputBytes) {
            abort = ArchiveOpenStatus::BudgetExceeded; break;
        }

        // 仅普通文件;跳目录/符号/硬链接/设备/FIFO(设计 §6.3)。
        if (archive_entry_filetype(e) != AE_IFREG) { archive_read_data_skip(a); continue; }
        // 加密条目:记录并跳过(§6.3 状态机末端判定)。
        if (archive_entry_is_encrypted(e)) { anyEncrypted = true; archive_read_data_skip(a); continue; }

        const QString displayPath =
            decodePathname(archive_entry_pathname_utf8(e), archive_entry_pathname(e));
        const QString suffix = QFileInfo(displayPath).suffix().toLower();
        if (suffix.isEmpty() || !m_imageExts.contains(suffix)) {
            archive_read_data_skip(a);
            continue;
        }

        const quint64 declared =
            archive_entry_size_is_set(e) ? quint64(archive_entry_size(e)) : 0;
        if (declared > m_budget.maxEntryBytes) { abort = ArchiveOpenStatus::BudgetExceeded; break; }

        // 写物理序唯一名 _raw_<physIdx>.<suffix>(内部路径永不参与,§6.1)。
        const QString tempPath =
            QDir(destDir).absoluteFilePath(QStringLiteral("_raw_%1.%2").arg(physIdx).arg(suffix));
        QFile f(tempPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            abort = ArchiveOpenStatus::IoError; break;
        }

        quint64 entryWritten = 0;
        bool    entryOk      = true;
        const void* buf = nullptr;
        size_t      len = 0;
        la_int64_t  off = 0;
        int rr;
        while ((rr = archive_read_data_block(a, &buf, &len, &off)) == ARCHIVE_OK) {
            if (cancelled())  { abort = ArchiveOpenStatus::Cancelled;      entryOk = false; break; }
            if (overTime())   { abort = ArchiveOpenStatus::BudgetExceeded; entryOk = false; break; }
            // 测试注入写失败(设计 §4 片1/§6.6)。
            if (hooks.faultBeforeWrite && hooks.faultBeforeWrite(physIdx, qint64(entryWritten))) {
                abort = ArchiveOpenStatus::DiskFull; entryOk = false; break;
            }
            const qint64 w = f.write(static_cast<const char*>(buf), qint64(len));
            if (w != qint64(len)) { abort = ArchiveOpenStatus::DiskFull; entryOk = false; break; }
            entryWritten += len;
            totalWritten += len;
            if (entryWritten > m_budget.maxEntryBytes ||
                totalWritten > m_budget.maxSessionBytes) {
                abort = ArchiveOpenStatus::BudgetExceeded; entryOk = false; break;
            }
        }
        if (entryOk && rr != ARCHIVE_EOF) { abort = ArchiveOpenStatus::Corrupt; entryOk = false; }

        f.close();
        if (!entryOk) {                    // 半档不发布(设计 §6.6)。
            f.remove();
            break;
        }

        ArchiveEntry ent;
        ent.displayPath  = displayPath;
        ent.sortKey      = displayPath;
        ent.suffix       = suffix;
        ent.declaredSize = declared;
        ent.actualSize   = entryWritten;
        ent.tempFilePath = tempPath;
        ent.state        = EntryState::Materialized;
        outEntries.append(ent);
        if (hooks.onEntryReady) hooks.onEntryReady(ent);
        ++physIdx;
    }

    // 加密状态机(设计 §6.3):综合逐条 is_encrypted、has_encrypted_entries、错误文本。
    const int encQuery = archive_read_has_encrypted_entries(a);   // >=0 计数 / -1 未知 / -2 不支持
    bool encrypted = anyEncrypted || encQuery > 0;
    if (abort == ArchiveOpenStatus::Ok && r != ARCHIVE_OK && r != ARCHIVE_EOF) {
        // 头读取错误(可能元数据加密或坏档)。
        const char* es = archive_error_string(a);
        const QString err = es ? QString::fromUtf8(es) : QString();
        if (err.contains(QStringLiteral("passphrase"), Qt::CaseInsensitive) ||
            err.contains(QStringLiteral("password"), Qt::CaseInsensitive) ||
            err.contains(QStringLiteral("encrypt"), Qt::CaseInsensitive))
            encrypted = true;
    }
    archive_read_free(a);

    // 中途致命中止:已删半档,清掉已发布的临时文件避免泄漏。
    if (abort != ArchiveOpenStatus::Ok) {
        for (const ArchiveEntry& en : outEntries) QFile::remove(en.tempFilePath);
        outEntries.clear();
        return abort;
    }

    if (!outEntries.isEmpty()) return ArchiveOpenStatus::Ok;   // 有图即成功(容忍部分跳过)
    if (encrypted)             return ArchiveOpenStatus::Encrypted;
    if (r != ARCHIVE_EOF)      return ArchiveOpenStatus::Corrupt;
    if (entryCount == 0)       return ArchiveOpenStatus::Empty;
    return ArchiveOpenStatus::NoImages;
}

// -------- 完成后:自然序排序 + 逻辑索引重命名(设计 §2.2b 阶段2)--------
void ArchiveExtractor::finalizeNaturalOrder(QVector<ArchiveEntry>& entries) {
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(entries.begin(), entries.end(),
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
