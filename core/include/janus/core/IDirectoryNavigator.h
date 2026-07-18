#pragma once

#include "janus/core/janus_core_export.h"

#include <QString>
#include <QStringList>

#include <memory>

namespace janus::core {

// 目录浏览游标：对某图片所在文件夹建立排序后的可显示图片列表，提供前后翻页（环绕）。
// 列表为 setCurrent 时刻的快照（无文件监控，属后续切片）。
class JANUS_CORE_API IDirectoryNavigator {
public:
    virtual ~IDirectoryNavigator() = default;

    // 以 seedPath（文件或目录）为基准建立所在目录的可显示图片列表并定位。
    // T9.2 异步契约:目录扫描在后台执行——合法 seed 文件(存在且扩展受
    // 支持)同步进入单条视图立即可看;目录/非法 seed 同步为空视图。全量
    // 列表后台补齐后经 kDirectoryScanCompleted 事件生效(locatePreferred
    // 保持定位或回退首张——旧「missing seed 回退首图」语义异步达成)。
    // 返回「seed 立即可用或扫描已受理」;扫描窗口内 count()/entries()
    // 只含 seed(isScanning() 探针区分)。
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

    // --- appended (T9.2 扫描后台化,ABI append-only) ---
    // 后台目录扫描在飞(setCurrent 受理后、scanCompleted 事件前)。
    // 多图快照型入口(放映/对比/批处理)在此窗口应延后或降级——窗口内
    // entries() 只含 seed 单条(设计 T9 §2.2)。refresh() 恒同步,不置位。
    virtual bool isScanning() const = 0;

    // --- appended (F21 压缩包直读,ABI append-only) ---
    // 当前 entries 来自压缩包(seed 为 .zip/.cbz/.rar/.cbr/.7z/.cb7)。archive 模式下
    // entries()/currentPath() 为已抽取的真实临时文件路径,下游解码零改动。
    virtual bool    isArchiveContext() const = 0;
    // 压缩包文件名(archive 模式标题用);非 archive 返回 {}。
    virtual QString archiveDisplayName() const = 0;
    // 不透明会话句柄(shared_ptr<ArchiveSession>):片3 多图窗口持之作 lease,
    // 令临时目录存活至窗口关闭——快照临时路径不悬空(设计 §3.2/§6.5)。非 archive 为空。
    virtual std::shared_ptr<void> archiveSessionHandle() const = 0;

    // --- appended (S-SETTINGS 七轮确认,ABI append-only) ---
    // 清空导航上下文:条目/游标/目录/压缩包会话全清,并推进扫描代际——
    // 在飞扫描的完成事件不再发布。用于「seed 复验失败且无文档可回」:不
    // 留隐藏的父目录上下文(方向键不得意外开图)。默认 no-op 保派生兼容。
    virtual void reset() {}

    // --- appended (F21 浏览器工作台 片1,ABI append-only) ---
    // archive 模式下按逻辑自然序 id + displayPath 双凭原子定位(displayPath 按
    // 分隔符归一化 \→/ 后比较;空串 = 只按 id)。成功 → 游标指向该条目并保证
    // 视图可达——被名称过滤排除时清过滤重建视图(用户显式跳转意图优先,设计
    // F21-archive-browser-ui §3.2;不得走「取路径再 setCurrent」:那会被过滤后
    // 认领击穿)。失败(越界/displayPath 失配/非 archive/扫描中)→ false,导航
    // 状态不变。默认 false 保派生兼容。
    virtual bool setCurrentArchiveEntry(int id, const QString& expectedDisplayPath) {
        Q_UNUSED(id); Q_UNUSED(expectedDisplayPath);
        return false;
    }
};

}  // namespace janus::core
