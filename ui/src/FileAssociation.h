#pragma once

// F34 片1 纯核心:文件关联格式目录 + 关联状态纯逻辑 + 当前默认应用探测 +
// 注册与注销全部关联。
// 落地设计见 docs/UI缺口落地与一致性返工路线图.md(Part A · F34)。
//
// 分层意图(与 COM 解耦以求可测):
//  - formatCatalog/computeAssocSummary 为纯逻辑,可完全单测(注入谓词);
//  - DefaultAppProbe 走 Win32 COM(QueryCurrentDefault),仅 Win 门控冒烟;
//  - unregisterAllAssociations 走 QSettings 注册表,注入根可测。

#include <QString>
#include <QStringList>
#include <QList>
#include <QScopeGuard>
#include <functional>
#include <vector>

namespace janus::ui::fileassoc {

// ProgId 单一真源(注册与回读/注销共用)。
QString progId();

// 一个格式条目(设计 .fmt 磁贴单元,S-SETTINGS 片1):一卡辖一或多个扩展
// 名(JPEG = jpg+jpeg),UI 勾选以条目整组通断;注册/注销/汇总计数仍是
// 扩展名粒度(注册表条目本就逐扩展)。
struct FormatEntry {
    QString     name;   // 面向用户格式名(JPEG / RAW · Sony)
    QStringList exts;   // 辖下扩展名(小写不带点)
};

// 一个格式分组(设计三分组:常用 / 现代 / RAW 与专业)。
struct FormatGroup {
    QString     id;     // "common" / "modern" / "raw"
    QString     title;  // 面向用户组名
    QString     hint;   // 组副描述
    bool        main;   // 主格式组?(横幅计数与「全选主格式」范围)
    QStringList exts;   // 小写扩展名(不带点;由 entries 机器展平派生)
    QList<FormatEntry> entries;   // 磁贴条目(卡序即展示序)
};

// 文件关联格式目录(单一真源)。展平集须与既有注册格式清单一致,
// 以保证 unregisterAllAssociations 能清掉 register 写下的全部条目。
const std::vector<FormatGroup>& formatCatalog();
QStringList allFormats();     // 全部扩展(展平,保目录顺序)
QStringList commonFormats();  // 主格式组扩展(横幅 / 全选主格式范围)

// 族闭包(片1 复核修正 中1):入参含族内任一扩展即补齐该族全部扩展。
// 注册器是「精确集」语义(未入选者会被移除),任何按扩展名拼出的注册目标
// (横幅待接管集等)交给它前必须过闭包,否则部分族集合会拆散既有关联。
// 返回按目录序排列;目录外扩展原样保留(防御:未知键不静默丢)。
QStringList familyClosure(const QStringList& exts);

// 待接管格式族数(确认轮修正 低):扩展名粒度的待接管集(commonNotDefault)
// 聚合为「命中任一扩展的格式条目数」——面向用户的「N 种常用图片格式」文案
// 单位是族,JPEG 双扩展不得数成 2。设置页横幅与主窗首运行提示共用。
int pendingFamilyCount(const QStringList& pendingExts);

// 关联状态摘要(纯逻辑,可完全单测)。
struct AssocSummary {
    int         registered = 0;   // 已关联(注册进 OpenWithProgids)的扩展数
    int         total = 0;        // 目录总扩展数
    QList<int>  perGroupRegistered;  // 与 formatCatalog() 同序,每组已关联数
    QStringList commonNotDefault;    // 主格式中「有效默认」仍非本程序者(横幅待接管集)
    bool bannerVisible() const { return !commonNotDefault.isEmpty(); }
};

// selected = 用户已注册集(config ui/assoc/extensions);isDefault = 有效默认
// 探测(生产 = DefaultAppProbe;测试 = 注入假谓词)。二者数据源不同(注册态
// vs 有效默认态),故都要传:汇总环/分组计数用注册态,横幅待接管用默认态。
// 计数前对 selected 归一(去空白、转小写);isDefault 谓词入参为不带点的小写
// 扩展名。谓词为空时按「未探测=非默认」处理(横幅可见,安全默认)。
AssocSummary computeAssocSummary(
    const QStringList& selected,
    const std::function<bool(const QString& ext)>& isDefault);

// 当前默认应用探测(Win32 COM QueryCurrentDefault + HKCU UserChoice 回退)。
class DefaultAppProbe {
public:
    virtual ~DefaultAppProbe() = default;
    // 该扩展(不带点,大小写不敏感)的「有效默认」ProgId 是否为本程序。
    // 非 Windows 恒 false。
    virtual bool isDefaultFor(const QString& ext) const;
    // 便捷:exts 中当前默认为本程序的子集。
    QStringList defaultExtensions(const QStringList& exts) const;
};

namespace detail {
template <typename CreateRegFn, typename QueryFn, typename ReleaseFn>
QStringList collectDefaultExtensions(const QStringList& exts,
                                     bool comUsable,
                                     CreateRegFn&& createReg,
                                     QueryFn&& queryExt,
                                     ReleaseFn&& releaseReg) {
    QStringList out;
    if (exts.isEmpty()) return out;
    auto* reg = comUsable ? createReg() : nullptr;
    const auto guard = qScopeGuard([&] {
        if (reg) releaseReg(reg);
    });
    for (const QString& raw : exts) {
        const QString e = raw.trimmed().toLower();
        if (e.isEmpty()) continue;
        if (queryExt(reg, e)) out << raw;
    }
    return out;
}
}  // namespace detail

// 注册事实回读(片2 复核修正):先验全局锚点(ProgId open command +
// 能力清单 ApplicationDescription(微软契约必需项)+ RegisteredApplications
// 指针须指向由 softwareRoot 派生的本能力树,任一不符即全部未注册——外壳
// 忽略指向死 ProgId 的候选,指错处/孤儿残留不算已关联;片4 复核 M2+确认
// 轮),再逐扩展查「打开方式」候选(OpenWithProgids 本 ProgId 值)与能力
// 清单映射双键——与 registerFileAssociations 写入集对称。汇总环/组计数以
// 此为真源;config ui/assoc/extensions 只是勾选草稿,部分写入失败或外部
// 改动后二者可能背离。呈现用途:不可读与不存在同按「未注册」显示(降级
// 可见,不假报已注册)。非 Windows 恒空。
QStringList registeredExtensions(
    const QString& softwareRoot = QStringLiteral("HKEY_CURRENT_USER\\Software"));

// B11-T1 诊断:本程序 ProgId 打开命令里的 exe 路径(未注册为空)。非 Windows 恒空。
QString registeredExePath(
    const QString& softwareRoot = QStringLiteral("HKEY_CURRENT_USER\\Software"));

// B11-T1 诊断:Windows 双击该扩展(不带点)时用的程序显示名;查不到为空。非 Windows 恒空。
QString defaultAppName(const QString& ext);

// 首运行引导判定(纯,片4):「不再提示」未置且从未探测过才提示。
bool shouldOfferOnboarding(bool dismissed, bool alreadyProbed);

// 文件关联注册(HKCU,无需管理员):ProgId+OpenWithProgids 进「打开
// 方式」候选;RegisteredApplications+Capabilities 进系统「默认应用」
// 列表(缺后者时设置页搜不到本程序)。all 中未选的扩展名同步移除。
// softwareRoot 缺省为真实 HKCU\Software,测试注入隔离根。返回「注册
// 表视图回读一致」:sync 后 status + 全键回读,删除项用原生三态查询
// 区分不存在/不可读(remove 失败与 ACL 拒读都不进 status,单靠它会
// 谎报);不承诺磁盘即时持久化(Qt 忽略 RegFlushKey 返回值)。真实根
// 无论成败一律广播 SHChangeNotify(部分写入也需外壳刷新),注入根
// 不触全局通知。
bool registerFileAssociations(
    const QStringList& selected, const QStringList& all,
    const QString& exePath,
    const QString& softwareRoot =
        QStringLiteral("HKEY_CURRENT_USER\\Software"));

// 注销本程序全部文件关联(与 registerFileAssociations 对称):移除 ProgId 子树、
// Capabilities 子树、RegisteredApplications 指针,并逐扩展删除 OpenWithProgids
// 下本 ProgId(只删自有值,不动系统扩展键与他程序关联)。softwareRoot 默认真实
// HKCU\Software;测试注入独立根(注入根不广播外壳通知)。返回「注册表视图回读
// 确认全部移除」。
bool unregisterAllAssociations(
    const QString& softwareRoot = QStringLiteral("HKEY_CURRENT_USER\\Software"));

}  // namespace janus::ui::fileassoc
