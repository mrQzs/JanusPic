#pragma once

#include "janus/core/IDirectoryNavigator.h"

#include <QStringList>
#include <QVector>

namespace janus::core {

class IImageSourceRegistry;

class DirectoryNavigator final : public IDirectoryNavigator {
public:
    explicit DirectoryNavigator(IImageSourceRegistry* registry);

    bool    setCurrent(const QString& seedPath) override;
    QString next()        override;
    QString previous()    override;
    QString first()       override;
    QString last()        override;
    QString currentPath() const override;
    int     index()       const override { return m_index; }
    int     count()       const override { return int(m_entries.size()); }
    QStringList entries() const override { return m_entries; }
    bool    refresh()     override;
    void    setSortMode(const QString& mode, bool descending) override;
    QString sortMode() const override { return m_sortMode; }
    bool    sortDescending() const override { return m_sortDescending; }
    void    setNameFilter(const QString& text) override;
    void    setNameFilter(const QString& text, NameFilterMode mode) override;
    NameFilterMode nameFilterMode() const override { return m_nameFilterMode; }
    QString nameFilter() const override { return m_nameFilter; }
    int     unfilteredCount() const override { return int(m_allEntries.size()); }

private:
    // T9.1:排序键预取——rescan 一次遍历把 entryInfoList 已填充的 stat
    // 结果收进条目(此前丢弃只留 path,mtime/size 排序时 comparePath 每次
    // 比较重新构造 QFileInfo = O(n·log n) 次文件系统 stat,万张网络盘
    // 灾难级)。applyView 过滤/排序自此纯内存。
    struct Entry {
        QString path;
        QString fileName;
        qint64  mtimeMs = -1;
        qint64  size    = -1;
    };

    void rescan(const QString& dirPath);
    void applyView(const QString& preferredPath = {}, int fallbackIndex = 0);
    void locatePreferred(const QString& preferredPath, int fallbackIndex);

    IImageSourceRegistry* m_registry = nullptr;
    QString               m_dirPath;
    QVector<Entry>        m_allEntries;
    QStringList           m_entries;   // 已排序的绝对路径(对外投影,接口不变)
    QString               m_sortMode = QStringLiteral("name");
    QString               m_nameFilter;
    NameFilterMode        m_nameFilterMode = NameFilterMode::Substring;
    bool                  m_sortDescending = false;
    int                   m_index = -1;
};

}  // namespace janus::core
