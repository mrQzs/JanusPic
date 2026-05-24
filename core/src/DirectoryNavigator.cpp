#include "DirectoryNavigator.h"

#include "janus/core/IImageSource.h"

#include <QCollator>
#include <QDir>
#include <QFileInfo>

#include <algorithm>

namespace janus::core {

DirectoryNavigator::DirectoryNavigator(IImageSourceRegistry* registry)
    : m_registry(registry) {}

bool DirectoryNavigator::setCurrent(const QString& seedPath) {
    const QFileInfo info(seedPath);
    QString dirPath;
    QString targetFile;   // 绝对路径；seed 为目录时为空
    if (info.isDir()) {
        dirPath = info.absoluteFilePath();
    } else {
        dirPath    = info.absolutePath();
        targetFile = info.absoluteFilePath();
    }

    rescan(dirPath);
    if (m_entries.isEmpty()) { m_index = -1; return false; }

    if (targetFile.isEmpty()) {
        m_index = 0;                       // 目录 seed -> 首张
    } else {
        m_index = 0;                       // 找不到则回退首张
        for (int i = 0; i < m_entries.size(); ++i) {
            if (QString::compare(m_entries.at(i), targetFile, Qt::CaseInsensitive) == 0) {
                m_index = i; break;
            }
        }
    }
    return true;
}

void DirectoryNavigator::rescan(const QString& dirPath) {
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

    QStringList paths;
    paths.reserve(files.size());
    for (const QFileInfo& fi : files) paths << fi.absoluteFilePath();

    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(paths.begin(), paths.end(),
              [&collator](const QString& a, const QString& b) {
                  return collator.compare(QFileInfo(a).fileName(),
                                          QFileInfo(b).fileName()) < 0;
              });
    m_entries = std::move(paths);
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
    if (m_index < 0 || m_index >= int(m_entries.size())) {
        // 空状态 / 异常：仍重扫一次（目录可能新增了文件），但 currentPath 视为不存在。
        if (m_entries.isEmpty()) return false;
    }
    const QString oldPath = (m_index >= 0 && m_index < int(m_entries.size()))
        ? m_entries.at(m_index) : QString();
    const int oldIdx = m_index;

    rescan(QFileInfo(oldPath.isEmpty() ? QString() : oldPath).absolutePath());

    if (m_entries.isEmpty()) { m_index = -1; return false; }
    if (!oldPath.isEmpty()) {
        for (int i = 0; i < m_entries.size(); ++i) {
            if (QString::compare(m_entries.at(i), oldPath, Qt::CaseInsensitive) == 0) {
                m_index = i;
                return true;
            }
        }
    }
    // 原路径不在了 → 钳到原 index 位置（取邻居）
    m_index = std::clamp(oldIdx, 0, int(m_entries.size()) - 1);
    return false;
}

}  // namespace janus::core
