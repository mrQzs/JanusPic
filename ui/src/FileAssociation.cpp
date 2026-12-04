#include <QCoreApplication>
#include "FileAssociation.h"
#include "janus/ui/UiShellRegistry.h"
#include "UiShellBackend.h"
#include <algorithm>   // 复核修正 中1:familyClosure any_of
#include <QSet>
#include <QSettings>

#include <string>
#include <vector>
// Platform file association probing and registration delegated to IFileAssociationService.
//
//
//
//
//
//
//
//
//
//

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

namespace {
std::shared_ptr<janus::spi::IFileAssociationService> assocService() {
    return janus::ui::platform::resolveShellService<janus::spi::IFileAssociationService>(
        &janus::ui::UiShellRegistry::fileAssociationService,
        &janus::ui::UiShellRegistry::setFileAssociationService,
        &janus::ui::platform::createDefaultFileAssociationService);
}

std::string toStd(const QString& s) {
    const QByteArray utf8 = s.toUtf8();
    return std::string(utf8.constData(), size_t(utf8.size()));
}

QString toQ(std::string_view sv) {
    return QString::fromUtf8(sv.data(), qsizetype(sv.size()));
}

std::vector<std::string> toStdList(const QStringList& list) {
    std::vector<std::string> out;
    out.reserve(size_t(list.size()));
    for (const QString& item : list) out.push_back(toStd(item));
    return out;
}

QStringList toQList(const std::vector<std::string>& list) {
    QStringList out;
    out.reserve(qsizetype(list.size()));
    for (const std::string& item : list) out.append(toQ(item));
    return out;
}
}  // namespace

bool DefaultAppProbe::isDefaultFor(const QString& ext) const {
    const auto svc = assocService();
    return svc && svc->isRegisteredDefault(toStd(ext));
}

QStringList DefaultAppProbe::defaultExtensions(const QStringList& exts) const {
    const auto svc = assocService();
    if (!svc || exts.isEmpty()) return {};
    return toQList(svc->defaultExtensions(toStdList(exts)));
}

// ───────────────────── registeredExtensions(注册事实回读) ─────────────────────

QStringList registeredExtensions(const QString& softwareRoot) {
    const auto svc = assocService();
    if (!svc) return {};
    return toQList(svc->registeredExtensions(toStd(progId()), toStdList(allFormats()), toStd(softwareRoot)));
}

QString registeredExePath(const QString& softwareRoot) {
    const auto svc = assocService();
    if (!svc) return {};
    return toQ(svc->registeredExecutablePath(toStd(progId()), toStd(softwareRoot)));
}

QString defaultAppName(const QString& ext) {
    const auto svc = assocService();
    if (!svc) return {};
    return toQ(svc->queryDefaultAppName(toStd(ext)));
}

bool shouldOfferOnboarding(bool dismissed, bool alreadyProbed) {
    return !dismissed && !alreadyProbed;
}

// ─────────────────────── unregisterAllAssociations ───────────────────────

bool unregisterAllAssociations(const QString& softwareRoot) {
    const auto svc = assocService();
    if (!svc) return false;
    return svc->unregisterAll(toStd(progId()), toStdList(allFormats()), toStd(softwareRoot));
}

bool registerFileAssociations(const QStringList& selected, const QStringList& all,
                              const QString& exePath,
                              const QString& softwareRoot) {
    const auto svc = assocService();
    if (!svc) return false;
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
    const QString typeName =
        qtTrId("JanusPic 图片");
//
//
//
//
//
//
//
//
//
//
//
//
    const QString appDesc =
        qtTrId("JanusPic 图片查看器");
    const bool ok = svc->registerExtensions(
        toStd(progId()), toStd(typeName), toStd(appDesc),
        toStdList(selected), toStdList(all), toStd(exePath), toStd(softwareRoot));
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
//
    if (ok) (void)qtTrId("JanusPic 图片");
    return ok;
}

}  // namespace janus::ui::fileassoc
