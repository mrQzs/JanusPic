#include "DirectoryNavigator.h"

#include "janus/core/IImageSource.h"

#include <QCollator>
#include <QDir>
#include <QFileInfo>
#include <QFileInfoList>
#include <QRegularExpression>

#include <algorithm>

namespace janus::core {

namespace {

bool samePath(const QString& a, const QString& b) {
    return QString::compare(a, b, Qt::CaseInsensitive) == 0;
}

int compareName(QCollator& collator, const QString& a, const QString& b) {
    return collator.compare(QFileInfo(a).fileName(), QFileInfo(b).fileName());
}

int comparePath(QCollator& collator, const QString& mode, const QString& a, const QString& b) {
    const QFileInfo ai(a);
    const QFileInfo bi(b);

    if (mode == QStringLiteral("mtime")) {
        if (ai.lastModified() < bi.lastModified()) return -1;
        if (ai.lastModified() > bi.lastModified()) return 1;
        return compareName(collator, a, b);
    }
    if (mode == QStringLiteral("size")) {
        if (ai.size() < bi.size()) return -1;
        if (ai.size() > bi.size()) return 1;
        return compareName(collator, a, b);
    }
    return compareName(collator, a, b);
}

}  // namespace

DirectoryNavigator::DirectoryNavigator(IImageSourceRegistry* registry)
    : m_registry(registry) {}

bool DirectoryNavigator::setCurrent(const QString& seedPath) {
    const QFileInfo info(seedPath);
    QString dirPath;
    QString targetFile;
    if (info.isDir()) {
        dirPath = info.absoluteFilePath();
    } else {
        dirPath    = info.absolutePath();
        targetFile = info.absoluteFilePath();
    }

    rescan(dirPath);
    applyView(targetFile, 0);
    if (m_entries.isEmpty()) { m_index = -1; return false; }

    if (targetFile.isEmpty())
        m_index = 0;
    return true;
}

void DirectoryNavigator::rescan(const QString& dirPath) {
    m_dirPath = dirPath;
    m_allEntries.clear();
    m_entries.clear();
    m_index = -1;

    const QStringList exts = m_registry ? m_registry->supportedExtensions() : QStringList{};
    QStringList filters;
    for (const QString& e : exts) {
        const QString pat = QStringLiteral("*.") + e.toLower();
        if (!filters.contains(pat)) filters << pat;
    }
    if (filters.isEmpty()) return;

    const QFileInfoList files =
        QDir(dirPath).entryInfoList(filters, QDir::Files, QDir::NoSort);

    m_allEntries.reserve(files.size());
    for (const QFileInfo& fi : files)
        m_allEntries << fi.absoluteFilePath();
}

void DirectoryNavigator::applyView(const QString& preferredPath, int fallbackIndex) {
    m_entries.clear();
    m_index = -1;

    const QString needle = m_nameFilter.trimmed();
    if (needle.isEmpty()) {
        m_entries = m_allEntries;
    } else if (m_nameFilterMode == NameFilterMode::Substring) {
        for (const QString& path : m_allEntries) {
            if (QFileInfo(path).fileName().contains(needle, Qt::CaseInsensitive))
                m_entries << path;
        }
    } else {
        // 通配符整名匹配，正则按部分匹配（搜索语义）。编译一次复用于全部条目。
        const QString pattern = (m_nameFilterMode == NameFilterMode::Wildcard)
            ? QRegularExpression::wildcardToRegularExpression(needle)
            : needle;
        const QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption);
        // 无效模式（用户输错正则）→ 不匹配任何项，m_entries 保持空，由 UI 提示。
        if (re.isValid()) {
            for (const QString& path : m_allEntries) {
                if (re.match(QFileInfo(path).fileName()).hasMatch())
                    m_entries << path;
            }
        }
    }

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(m_entries.begin(), m_entries.end(),
              [this, &collator](const QString& a, const QString& b) {
                  const int cmp = comparePath(collator, m_sortMode, a, b);
                  return m_sortDescending ? cmp > 0 : cmp < 0;
              });

    locatePreferred(preferredPath, fallbackIndex);
}

void DirectoryNavigator::locatePreferred(const QString& preferredPath, int fallbackIndex) {
    if (m_entries.isEmpty()) { m_index = -1; return; }

    if (!preferredPath.isEmpty()) {
        for (int i = 0; i < m_entries.size(); ++i) {
            if (samePath(m_entries.at(i), preferredPath)) {
                m_index = i;
                return;
            }
        }
    }
    m_index = std::clamp(fallbackIndex, 0, int(m_entries.size()) - 1);
}

QString DirectoryNavigator::currentPath() const {
    if (m_index < 0 || m_index >= int(m_entries.size())) return {};
    return m_entries.at(m_index);
}

QString DirectoryNavigator::next() {
    if (m_entries.isEmpty()) return {};
    m_index = (m_index + 1) % int(m_entries.size());
    return currentPath();
}

QString DirectoryNavigator::previous() {
    if (m_entries.isEmpty()) return {};
    const int n = int(m_entries.size());
    m_index = (m_index - 1 + n) % n;
    return currentPath();
}

QString DirectoryNavigator::first() {
    if (m_entries.isEmpty()) return {};
    m_index = 0;
    return currentPath();
}

QString DirectoryNavigator::last() {
    if (m_entries.isEmpty()) return {};
    m_index = int(m_entries.size()) - 1;
    return currentPath();
}

bool DirectoryNavigator::refresh() {
    const QString oldPath = currentPath();
    const int oldIdx = m_index;

    if (m_dirPath.isEmpty()) return false;
    rescan(m_dirPath);
    applyView(oldPath, oldIdx);

    if (m_entries.isEmpty()) { m_index = -1; return false; }
    return !oldPath.isEmpty() && samePath(currentPath(), oldPath);
}

void DirectoryNavigator::setSortMode(const QString& mode, bool descending) {
    const QString normalized = (mode == QStringLiteral("mtime") || mode == QStringLiteral("size"))
        ? mode : QStringLiteral("name");
    if (m_sortMode == normalized && m_sortDescending == descending) return;

    const QString oldPath = currentPath();
    m_sortMode = normalized;
    m_sortDescending = descending;
    applyView(oldPath, 0);
}

void DirectoryNavigator::setNameFilter(const QString& text) {
    // 单参版固定为子串模式，保持既有插件/调用方行为不变。
    setNameFilter(text, NameFilterMode::Substring);
}

void DirectoryNavigator::setNameFilter(const QString& text, NameFilterMode mode) {
    const QString normalized = text.trimmed();
    if (m_nameFilter == normalized && m_nameFilterMode == mode) return;

    const QString oldPath = currentPath();
    m_nameFilter = normalized;
    m_nameFilterMode = mode;
    applyView(oldPath, 0);
}

}  // namespace janus::core
