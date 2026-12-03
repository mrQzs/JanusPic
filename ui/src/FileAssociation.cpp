#include <QCoreApplication>
#include "FileAssociation.h"
#include "janus/base/Win32ComScope.h"
#include <algorithm>   // 复核修正 中1:familyClosure any_of
#include <QSet>
#include <QSettings>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shlobj.h>     // SHChangeNotify、SHCNE_ASSOCCHANGED
#include <shobjidl.h>   // IApplicationAssociationRegistration、QueryCurrentDefault
#include <shlwapi.h>    // AssocQueryStringW(诊断页的默认应用名)
#include <iterator>
#endif

namespace janus::ui::fileassoc {

QString progId() { return QStringLiteral("JanusPic.Image"); }

const std::vector<FormatGroup>& formatCatalog() {
    // 展平集(exts)由 entries 机器派生:单一真源是条目表,防手写两份背离——
    // unregisterAllAssociations 依赖展平集清掉 register 写下的全部条目(15 项)。
    // 条目名/归组对齐设计 settings.js FMT(仅收录本程序已注册格式,不扩表)。
    static const std::vector<FormatGroup> kCatalog = [] {
        const auto make = [](const char* id, const QString& title,
                             const QString& hint, bool main,
                             QList<FormatEntry> entries) {
            FormatGroup g;
            g.id = QLatin1String(id);
            g.title = title;
            g.hint = hint;
            g.main = main;
            g.entries = std::move(entries);
            for (const FormatEntry& e : g.entries) g.exts += e.exts;
            return g;
        };
        return std::vector<FormatGroup>{
            make("common", qtTrId("常用图片格式"),
                 qtTrId("建议全部启用"), true,
                 {{QStringLiteral("JPEG"),
                   {QStringLiteral("jpg"), QStringLiteral("jpeg")}},
                  {QStringLiteral("PNG"), {QStringLiteral("png")}},
                  {QStringLiteral("GIF"), {QStringLiteral("gif")}},
                  {QStringLiteral("BMP"), {QStringLiteral("bmp")}},
                  {QStringLiteral("WebP"), {QStringLiteral("webp")}}}),
            make("modern", qtTrId("现代格式"),
                 qtTrId("新一代高效编码"), false,
                 {{QStringLiteral("HEIC"), {QStringLiteral("heic")}},
                  {QStringLiteral("AVIF"), {QStringLiteral("avif")}},
                  {QStringLiteral("JPEG XL"), {QStringLiteral("jxl")}}}),
            make("raw", qtTrId("RAW 与专业"),
                 qtTrId("摄影 / 设计源文件"), false,
                 {{QStringLiteral("TIFF"),
                   {QStringLiteral("tif"), QStringLiteral("tiff")}},
                  {QStringLiteral("SVG"), {QStringLiteral("svg")}},
                  {QStringLiteral("ICO"), {QStringLiteral("ico")}},
                  {QStringLiteral("RAW · Sony"), {QStringLiteral("arw")}},
                  {QStringLiteral("RAW · Canon"), {QStringLiteral("cr2")}}})};
    }();
    return kCatalog;
}

QStringList allFormats() {
    QStringList out;
    for (const FormatGroup& g : formatCatalog()) out += g.exts;
    return out;
}

QStringList commonFormats() {
    for (const FormatGroup& g : formatCatalog())
        if (g.main) return g.exts;
    return {};
}

QStringList familyClosure(const QStringList& exts) {
    QSet<QString> want;
    for (const QString& e : exts) {
        const QString n = e.trimmed().toLower();
        if (!n.isEmpty()) want.insert(n);
    }
    QStringList out;
    QSet<QString> known;
    for (const FormatGroup& g : formatCatalog())
        for (const FormatEntry& en : g.entries) {
            for (const QString& x : en.exts) known.insert(x);
            const bool hit = std::any_of(
                en.exts.cbegin(), en.exts.cend(),
                [&want](const QString& x) { return want.contains(x); });
            if (hit) out += en.exts;   // 整族补齐,按目录序
        }
    for (const QString& e : exts) {   // 目录外扩展保留(按入参序附尾)
        const QString n = e.trimmed().toLower();
        if (!n.isEmpty() && !known.contains(n) && !out.contains(n)) out << n;
    }
    return out;
}

int pendingFamilyCount(const QStringList& pendingExts) {
    QSet<QString> pending;
    for (const QString& e : pendingExts) {
        const QString n = e.trimmed().toLower();
        if (!n.isEmpty()) pending.insert(n);
    }
    if (pending.isEmpty()) return 0;
    int families = 0;
    for (const FormatGroup& g : formatCatalog())
        for (const FormatEntry& en : g.entries)
            if (std::any_of(en.exts.cbegin(), en.exts.cend(),
                            [&pending](const QString& x) {
                                return pending.contains(x);
                            }))
                ++families;
    return families;
}

AssocSummary computeAssocSummary(
    const QStringList& selected,
    const std::function<bool(const QString&)>& isDefault) {
    // selected 归一为不带点小写集合,防大小写/空白差异漏计。
    QSet<QString> sel;
    for (const QString& e : selected) {
        const QString n = e.trimmed().toLower();
        if (!n.isEmpty()) sel.insert(n);
    }
    AssocSummary s;
    for (const FormatGroup& g : formatCatalog()) {
        int gcount = 0;
        for (const QString& ext : g.exts) {
            ++s.total;
            if (sel.contains(ext)) {
                ++gcount;
                ++s.registered;
            }
            // 主格式的横幅待接管集用「有效默认」而非注册态(避免已设默认后
            // 仍反复提示);谓词缺省时按未探测=非默认处理(横幅可见,安全)。
            if (g.main && (!isDefault || !isDefault(ext)))
                s.commonNotDefault << ext;
        }
        s.perGroupRegistered << gcount;
    }
    return s;
}

// ───────────────────────── DefaultAppProbe ─────────────────────────

#ifdef Q_OS_WIN
namespace {
// HKCU UserChoice 回退:COM 建不起或无有效默认时读 Explorer\FileExts。
bool userChoiceIsOurs(const QString& extLower) {
    QSettings fe(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows"
                                "\\CurrentVersion\\Explorer\\FileExts"),
                 QSettings::NativeFormat);
    const QString pid =
        fe.value(QStringLiteral(".%1/UserChoice/ProgId").arg(extLower)).toString();
    return pid == progId();
}

bool queryDefaultWithInterface(IApplicationAssociationRegistration* reg,
                               const QString& extLower) {
    if (!reg) return userChoiceIsOurs(extLower);
    LPWSTR cur = nullptr;
    const QString dot = QStringLiteral(".") + extLower;
    const HRESULT hr = reg->QueryCurrentDefault(
        reinterpret_cast<const wchar_t*>(dot.utf16()),
        AT_FILEEXTENSION, AL_EFFECTIVE, &cur);
    if (SUCCEEDED(hr) && cur) {
        const bool ours = (QString::fromWCharArray(cur) == progId());
        CoTaskMemFree(cur);
        return ours;
    }
    return userChoiceIsOurs(extLower);
}
}  // namespace

bool DefaultAppProbe::isDefaultFor(const QString& ext) const {
    const QString e = ext.trimmed().toLower();
    if (e.isEmpty()) return false;
    const janus::base::ComApartmentScope com;
    IApplicationAssociationRegistration* reg = nullptr;
    if (com.usable()) {
        const HRESULT hr = CoCreateInstance(
            CLSID_ApplicationAssociationRegistration,
            nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&reg));
        if (FAILED(hr)) reg = nullptr;
    }
    const auto guard = qScopeGuard([&] {
        if (reg) reg->Release();
    });
    return queryDefaultWithInterface(reg, e);
}
#else
bool DefaultAppProbe::isDefaultFor(const QString&) const { return false; }
#endif

QStringList DefaultAppProbe::defaultExtensions(const QStringList& exts) const {
#ifndef Q_OS_WIN
    Q_UNUSED(exts);
    return {};
#else
    if (exts.isEmpty()) return {};
    const janus::base::ComApartmentScope com;
    return detail::collectDefaultExtensions(
        exts, com.usable(),
        []() -> IApplicationAssociationRegistration* {
            IApplicationAssociationRegistration* reg = nullptr;
            const HRESULT hr = CoCreateInstance(
                CLSID_ApplicationAssociationRegistration,
                nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&reg));
            return SUCCEEDED(hr) ? reg : nullptr;
        },
        [](IApplicationAssociationRegistration* reg, const QString& extLower) {
            return queryDefaultWithInterface(reg, extLower);
        },
        [](IApplicationAssociationRegistration* reg) { reg->Release(); });
#endif
}

// ───────────────────── registeredExtensions(注册事实回读) ─────────────────────

QStringList registeredExtensions(const QString& softwareRoot) {
#ifndef Q_OS_WIN
    Q_UNUSED(softwareRoot);
    return {};
#else
    QSettings sw(softwareRoot, QSettings::NativeFormat);
    const QString pid = progId();
    // 片4 复核修正 M2(+确认轮):先验全局锚点——外壳会忽略指向未注册
    // ProgId 的 OpenWithProgids(注销先删 ProgId,部分失败会留孤儿逐扩展
    // 值);「默认应用」登记要求 RegisteredApplications 指针**指向本能力
    // 树**(与 registerFileAssociations 同式派生,大小写不敏感;指错处即
    // 孤儿)且 ApplicationDescription 非空(微软 Default Programs 契约的
    // 必需项;ApplicationName 是可选项,不作锚点)。任一锚点不符即全部
    // 视为未注册。
    QString rel = softwareRoot;
    rel.remove(0, rel.indexOf(QLatin1Char('\\')) + 1);
    const QString capPath = rel + QStringLiteral("\\JanusPic\\Capabilities");
    if (sw.value(QStringLiteral("Classes/%1/shell/open/command/.").arg(pid))
            .toString().isEmpty()
        || sw.value(QStringLiteral(
                        "JanusPic/Capabilities/ApplicationDescription"))
               .toString().isEmpty()
        || sw.value(QStringLiteral("RegisteredApplications/JanusPic"))
                   .toString().compare(capPath, Qt::CaseInsensitive) != 0)
        return {};
    QStringList out;
    for (const QString& ext : allFormats()) {
        // 双键对称校验(与 register 写入集一致):任一缺失即视为未注册。
        if (sw.contains(QStringLiteral("Classes/.%1/OpenWithProgids/%2")
                            .arg(ext, pid))
            && sw.value(QStringLiteral(
                            "JanusPic/Capabilities/FileAssociations/.%1")
                            .arg(ext)).toString() == pid)
            out << ext;
    }
    return out;
#endif
}

QString registeredExePath(const QString& softwareRoot) {
#ifndef Q_OS_WIN
    Q_UNUSED(softwareRoot);
    return {};
#else
    const QSettings sw(softwareRoot, QSettings::NativeFormat);
    const QString cmd = sw.value(QStringLiteral("Classes/%1/shell/open/command/.").arg(progId()))
                            .toString().trimmed();
    if (!cmd.startsWith(QLatin1Char('"'))) return cmd.section(QLatin1Char(' '), 0, 0);
    const qsizetype end = cmd.indexOf(QLatin1Char('"'), 1);
    return end > 1 ? cmd.mid(1, end - 1) : QString();
#endif
}

QString defaultAppName(const QString& ext) {
#ifndef Q_OS_WIN
    Q_UNUSED(ext);
    return {};
#else
    const QString dot = QStringLiteral(".") + ext.trimmed().toLower();
    wchar_t name[512];
    DWORD len = DWORD(std::size(name));
    const HRESULT hr = AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_FRIENDLYAPPNAME,
                                         reinterpret_cast<const wchar_t*>(dot.utf16()), nullptr, name, &len);
    return SUCCEEDED(hr) ? QString::fromWCharArray(name).trimmed() : QString();
#endif
}

bool shouldOfferOnboarding(bool dismissed, bool alreadyProbed) {
    return !dismissed && !alreadyProbed;
}

// ─────────────────────── unregisterAllAssociations ───────────────────────

namespace {
#ifdef Q_OS_WIN
// 三态删除校验:ACL 拒读时 QSettings::contains() 也返回 false,会把「不可读」
// 伪装成「已删除」。原生查询区分 ERROR_FILE_NOT_FOUND(确实不存在)与拒读等
// (未确认,按未删计)。
bool winValueDefinitelyAbsent(const QString& softwareRoot, const QString& subKey,
                              const QString& valueName) {
    HKEY hive = nullptr;
    if (softwareRoot.startsWith(QLatin1String("HKEY_CURRENT_USER")))
        hive = HKEY_CURRENT_USER;
    else if (softwareRoot.startsWith(QLatin1String("HKEY_LOCAL_MACHINE")))
        hive = HKEY_LOCAL_MACHINE;
    else
        return false;   // 未知根:按未确认处理
    QString path = softwareRoot.section(QLatin1Char('\\'), 1);
    if (!path.isEmpty()) path += QLatin1Char('\\');
    path += subKey;
    HKEY h = nullptr;
    const LSTATUS open = RegOpenKeyExW(
        hive, reinterpret_cast<const wchar_t*>(path.utf16()), 0, KEY_QUERY_VALUE,
        &h);
    if (open == ERROR_FILE_NOT_FOUND) return true;   // 整键不存在
    if (open != ERROR_SUCCESS) return false;         // 拒读等:未确认
    const LSTATUS q = RegQueryValueExW(
        h, reinterpret_cast<const wchar_t*>(valueName.utf16()), nullptr, nullptr,
        nullptr, nullptr);
    RegCloseKey(h);
    return q == ERROR_FILE_NOT_FOUND;
}
// 整键三态校验:仅 RegOpenKeyExW 明确 ERROR_FILE_NOT_FOUND 才算「键确实不存在」。
// 值级校验分不清「键已删」与「键仍在但恰缺此值」——ProgId/Capabilities 是本
// 程序独占子树,须验整键消失(残留子键如 shell/open/command 属未删干净)。
bool winKeyDefinitelyAbsent(const QString& softwareRoot, const QString& subKey) {
    HKEY hive = nullptr;
    if (softwareRoot.startsWith(QLatin1String("HKEY_CURRENT_USER")))
        hive = HKEY_CURRENT_USER;
    else if (softwareRoot.startsWith(QLatin1String("HKEY_LOCAL_MACHINE")))
        hive = HKEY_LOCAL_MACHINE;
    else
        return false;
    QString path = softwareRoot.section(QLatin1Char('\\'), 1);
    if (!path.isEmpty()) path += QLatin1Char('\\');
    path += subKey;
    HKEY h = nullptr;
    const LSTATUS open = RegOpenKeyExW(
        hive, reinterpret_cast<const wchar_t*>(path.utf16()), 0, KEY_QUERY_VALUE,
        &h);
    if (open == ERROR_FILE_NOT_FOUND) return true;   // 键确实不存在
    if (open == ERROR_SUCCESS) {                     // 键仍在(可能有残留子键)
        RegCloseKey(h);
        return false;
    }
    return false;   // 拒读等:未确认
}
#endif
}  // namespace

bool unregisterAllAssociations(const QString& softwareRoot) {
    QSettings sw(softwareRoot, QSettings::NativeFormat);
    // ProgId 子树 + Capabilities 子树 + 注册指针整体移除。只删 register 写下的
    // JanusPic\Capabilities,不碰 HKCU\Software\JanusPic 下可能存在的应用自有
    // 配置(Codex 复核 P2:remove("JanusPic") 会连带清掉无关注册表状态)。
    sw.remove(QStringLiteral("Classes/JanusPic.Image"));
    sw.remove(QStringLiteral("JanusPic/Capabilities"));
    sw.remove(QStringLiteral("RegisteredApplications/JanusPic"));
    // 逐扩展只删自有 ProgId 值,不动系统 .<ext> 键与他程序 OpenWithProgids。
    const QString pid = progId();
    for (const QString& ext : allFormats())
        sw.remove(QStringLiteral("Classes/.%1/OpenWithProgids/%2").arg(ext, pid));
    sw.sync();

    // status 只报写入错误;QSettings::remove() 失败仅告警(qsettings_win.cpp),
    // 故 sync 后回读校验。bool 语义=「注册表视图回读确认移除」。
    bool ok = sw.status() == QSettings::NoError;
#ifdef Q_OS_WIN
    // 本程序独占子树验整键消失(Codex 复核 P2:值级校验会把「键仍在但缺此值」
    // 误判为已删,残留 shell 命令/关联映射即漏网)。OpenWithProgids 与
    // RegisteredApplications 是与系统/他程序共享的键,只需验自有值消失。
    if (ok)
        ok = winKeyDefinitelyAbsent(softwareRoot,
                 QStringLiteral("Classes\\JanusPic.Image"))
          && winKeyDefinitelyAbsent(softwareRoot,
                 QStringLiteral("JanusPic\\Capabilities"))
          && winValueDefinitelyAbsent(softwareRoot,
                 QStringLiteral("RegisteredApplications"),
                 QStringLiteral("JanusPic"));
    for (const QString& ext : allFormats()) {
        if (!ok) break;
        ok = winValueDefinitelyAbsent(softwareRoot,
                 QStringLiteral("Classes\\.%1\\OpenWithProgids").arg(ext), pid);
    }
    // 真实根广播外壳刷新;注入根(测试)不广播全局通知。
    if (softwareRoot == QLatin1String("HKEY_CURRENT_USER\\Software"))
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
#else
    if (ok)
        ok = !sw.contains(QStringLiteral("Classes/JanusPic.Image/."))
          && !sw.contains(QStringLiteral("JanusPic/Capabilities/ApplicationName"))
          && !sw.contains(QStringLiteral("RegisteredApplications/JanusPic"));
#endif
    return ok;
}

bool registerFileAssociations(const QStringList& selected, const QStringList& all,
                              const QString& exePath,
                              const QString& softwareRoot) {
    QSettings sw(softwareRoot, QSettings::NativeFormat);
    const QString pid = progId();
    // ProgId(「打开方式」候选的落点)。类型图标用 exe 第二图标组——扁平版
    // 文件类型图标(设计稿 B1-03,产品决定 2026-10-22;与安装器同指「exe,1」)。
    // 早先指主程序 logo 时小图标/列表视图整片变 logo(用户实报),此后改用
    // imageres 通用图标;现在主程序图标换金属版,关联文件独立用扁平版。
    // 缩略图由系统 SystemFileAssociations 提供器渲染,不受关联影响。
    sw.setValue(QStringLiteral("Classes/%1/.").arg(pid),
                qtTrId("JanusPic 图片"));
    const QString typeIcon = QStringLiteral("\"%1\",1").arg(exePath);
    sw.setValue(QStringLiteral("Classes/%1/DefaultIcon/.").arg(pid),
                typeIcon);
    const QString cmd =
        QStringLiteral("\"%1\" \"%2\"").arg(exePath, QStringLiteral("%1"));
    sw.setValue(QStringLiteral("Classes/%1/shell/open/command/.").arg(pid),
                cmd);
    // 能力清单:系统「默认应用」列表只枚举 RegisteredApplications 指到的
    // Capabilities(缺这段时设置页搜不到本程序——用户实报的空列表)。
    const QString appIcon = QStringLiteral("\"%1\",0").arg(exePath);
    sw.setValue(QStringLiteral("JanusPic/Capabilities/ApplicationName"),
                QStringLiteral("JanusPic"));
    sw.setValue(QStringLiteral("JanusPic/Capabilities/ApplicationDescription"),
                qtTrId("JanusPic 图片查看器"));
    sw.setValue(QStringLiteral("JanusPic/Capabilities/ApplicationIcon"),
                appIcon);
    const auto openWithKey = [&pid](const QString& ext) {
        return QStringLiteral("Classes/.%1/OpenWithProgids/%2")
            .arg(ext, pid);
    };
    const auto capKey = [](const QString& ext) {
        return QStringLiteral("JanusPic/Capabilities/FileAssociations/.%1")
            .arg(ext);
    };
    for (const QString& ext : all) {
        if (selected.contains(ext)) {
            sw.setValue(openWithKey(ext), QString());
            sw.setValue(capKey(ext), pid);
        } else {
            sw.remove(openWithKey(ext));
            sw.remove(capKey(ext));
        }
    }
    // RegisteredApplications 的值是 HKCU 下的相对路径(去掉根键名)。
    QString rel = softwareRoot;
    rel.remove(0, rel.indexOf(QLatin1Char('\\')) + 1);
    const QString regVal = rel + QStringLiteral("\\JanusPic\\Capabilities");
    sw.setValue(QStringLiteral("RegisteredApplications/JanusPic"), regVal);
    sw.sync();
    // status 只能报告写入错误;QSettings::remove() 失败仅告警不进 status
    // (qsettings_win.cpp),故 sync 后全键回读校验。bool 语义=「注册表
    // 视图回读一致」(Qt 忽略 RegFlushKey 返回值,不承诺即时持久化,
    // 回读证明的是外壳可见状态)(Codex 复核二/三轮)。
    bool ok = sw.status() == QSettings::NoError;
    if (ok)
        ok = sw.value(QStringLiteral("Classes/%1/.").arg(pid))
                     .toString() == qtTrId("JanusPic 图片")
          && sw.value(QStringLiteral("Classes/%1/DefaultIcon/.").arg(pid))
                     .toString() == typeIcon
          && sw.value(QStringLiteral(
                          "Classes/%1/shell/open/command/.").arg(pid))
                     .toString() == cmd
          && sw.value(QStringLiteral("JanusPic/Capabilities/ApplicationName"))
                     .toString() == QLatin1String("JanusPic")
          && !sw.value(QStringLiteral(
                           "JanusPic/Capabilities/ApplicationDescription"))
                  .toString().isEmpty()
          && sw.value(QStringLiteral("JanusPic/Capabilities/ApplicationIcon"))
                     .toString() == appIcon
          && sw.value(QStringLiteral("RegisteredApplications/JanusPic"))
                     .toString() == regVal;
    for (const QString& ext : all) {
        if (!ok) break;
        if (selected.contains(ext)) {
            ok = sw.contains(openWithKey(ext))
              && sw.value(capKey(ext)).toString() == pid;
        } else {
#ifdef Q_OS_WIN
            // contains()==false 分不清「不存在」与「不可读」(ACL 拒读
            // 会伪装成删除成功),用原生三态校验(三轮中1)。
            ok = winValueDefinitelyAbsent(softwareRoot,
                     QStringLiteral("Classes\\.%1\\OpenWithProgids").arg(ext),
                     pid)
              && winValueDefinitelyAbsent(softwareRoot,
                     QStringLiteral("JanusPic\\Capabilities\\FileAssociations"),
                     QStringLiteral(".%1").arg(ext));
#else
            ok = !sw.contains(openWithKey(ext)) && !sw.contains(capKey(ext));
#endif
        }
    }
#ifdef Q_OS_WIN
    // 通知外壳关联已变,否则「默认应用」/资源管理器要等重启才刷新。
    // 真实根一律广播——失败也可能已部分写入,外壳同样需要刷新(二轮
    // 中2)。QSettings 分不清「零变化」与「部分变化」,完全拒写时会白
    // 广播一次(一次缓存失效),代价低于漏刷新部分写入,属已知取舍
    // (三轮低2)。注入根(测试)不广播全局通知。
    if (softwareRoot == QLatin1String("HKEY_CURRENT_USER\\Software"))
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
#endif
    return ok;
}

}  // namespace janus::ui::fileassoc
