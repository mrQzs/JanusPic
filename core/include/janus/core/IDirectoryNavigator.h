#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>
#include <QStringList>

namespace janus::core {

// 目录浏览游标：对某图片所在文件夹建立排序后的可显示图片列表，提供前后翻页（环绕）。
// 列表为 setCurrent 时刻的快照（无文件监控，属后续切片）。
class JANUS_CORE_API IDirectoryNavigator {
public:
    virtual ~IDirectoryNavigator() = default;

    // 以 seedPath（文件或目录）为基准扫描所在目录、建立列表并定位游标。
    // seed 为文件则定位到它；为目录则定位首张。返回是否至少有一张可显示图片。
    virtual bool    setCurrent(const QString& seedPath) = 0;
    virtual QString next()        = 0;   // 移到下一张并返回其路径（环绕）；空列表返回 {}
    virtual QString previous()    = 0;
    virtual QString first()       = 0;
    virtual QString last()        = 0;
    virtual QString currentPath() const = 0;
    virtual int     index()       const = 0;   // 当前游标下标；空列表为 -1
    virtual int     count()       const = 0;

    // --- appended (keep new methods below this line for ABI stability) ---
    virtual QStringList entries() const = 0;   // 有序绝对路径快照

    // 重扫当前目录、保留游标在原 currentPath（已删除则取最近邻居 / clamp）。
    // 返回原 currentPath 是否仍存在。空状态（count()==0）下返回 false 不变。
    virtual bool refresh() = 0;

    virtual void setSortMode(const QString& mode, bool descending) = 0;
    virtual QString sortMode() const = 0;
    virtual bool sortDescending() const = 0;
    virtual void setNameFilter(const QString& text) = 0;
    virtual QString nameFilter() const = 0;
    virtual int unfilteredCount() const = 0;

    // --- appended (P04 文件名搜索：通配符 / 正则模式，ABI append-only) ---
    // 文件名匹配模式。Substring=子串（默认，与单参 setNameFilter 等价）；
    // Wildcard=通配符（* ?，按整文件名匹配）；Regex=正则（部分匹配=搜索）。
    enum class NameFilterMode { Substring = 0, Wildcard = 1, Regex = 2 };
    // 以指定模式设置过滤串（大小写不敏感）。无效的正则/通配符 → 匹配结果为空
    // （count()==0），调用方据此提示"无匹配/无效模式"。
    virtual void setNameFilter(const QString& text, NameFilterMode mode) = 0;
    virtual NameFilterMode nameFilterMode() const = 0;
};

}  // namespace janus::core
