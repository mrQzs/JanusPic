#pragma once

#include "janus/core/IDirectoryNavigator.h"

#include <QStringList>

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
    void rescan(const QString& dirPath);
    void applyView(const QString& preferredPath = {}, int fallbackIndex = 0);
    void locatePreferred(const QString& preferredPath, int fallbackIndex);

    IImageSourceRegistry* m_registry = nullptr;
    QString               m_dirPath;
    QStringList           m_allEntries;
    QStringList           m_entries;   // 已排序的绝对路径
    QString               m_sortMode = QStringLiteral("name");
    QString               m_nameFilter;
    NameFilterMode        m_nameFilterMode = NameFilterMode::Substring;
    bool                  m_sortDescending = false;
    int                   m_index = -1;
};

}  // namespace janus::core
