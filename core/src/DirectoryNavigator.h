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

private:
    void rescan(const QString& dirPath);

    IImageSourceRegistry* m_registry = nullptr;
    QString               m_dirPath;
    QStringList           m_entries;   // 已排序的绝对路径
    int                   m_index = -1;
};

}  // namespace janus::core
