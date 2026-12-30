#pragma once

#include "janus/plugin/ThemeTypes.h"
#include "janus/ui/DailyToolbarLayout.h"

#include <QString>
#include <QVariantList>
#include <QtGlobal>

#include <array>
#include <optional>
#include <vector>

namespace janus::ui {

// 使用模式(产品文档 03 §4、设计稿 B2-01):只调整主工具栏的专属工具段与画布
// 右键的模式动作,全部功能仍可从菜单、「更多」和 Ctrl+K 找到。切换不重开图片、
// 不打断编辑与后台任务,不改语言和快捷键(文档 03 §6.3)。主题默认跟着模式走
// (用户 2026-10-29 改定,压过文档 03 §6.3):看图组绿白,动手组红黑。
enum class UsageMode { Daily, Office, Organize, Create, Reader, Batch };

struct UsageModeInfo {
    UsageMode   mode;
    const char* configId;   // 写入 ui/usageMode;M1 沿用早已落盘的 "daily"
    const char* title;      // qtTrId 源
    const char* summary;    // 只作提示 / 读屏描述,不画在菜单上(AGENTS.md 规则 6)
    const char* iconId;     // IconRepository
    bool        viewing;    // 看图组(M1 / M3 / M5);否则动手组(M2 / M4 / M6)
};

inline const std::array<UsageModeInfo, 6>& usageModes() {
    static const std::array<UsageModeInfo, 6> modes = {{
        {UsageMode::Daily,    "daily",    QT_TRID_NOOP("日常看图"),
         QT_TRID_NOOP("打开图片、快速翻阅，偶尔编辑"), "eye", true},
        {UsageMode::Office,   "office",   QT_TRID_NOOP("截图与办公"),
         QT_TRID_NOOP("标注打码、提取文字、整理成文档"), "mode-office", false},
        {UsageMode::Organize, "organize", QT_TRID_NOOP("整理与选片"),
         QT_TRID_NOOP("浏览照片、对比挑选、整理文件"), "mode-organize", true},
        {UsageMode::Create,   "create",   QT_TRID_NOOP("修图与创作"),
         QT_TRID_NOOP("调整画面、添加效果、使用本地 AI"), "mode-create", false},
        {UsageMode::Reader,   "reader",   QT_TRID_NOOP("漫画与长图"),
         QT_TRID_NOOP("阅读压缩包、双页漫画和单张长图"), "book", true},
        {UsageMode::Batch,    "batch",    QT_TRID_NOOP("批量处理与输出"),
         QT_TRID_NOOP("一次处理多张图，统一尺寸和格式"), "batch", false},
    }};
    return modes;
}

inline const UsageModeInfo& usageModeInfo(UsageMode mode) {
    for (const auto& info : usageModes())
        if (info.mode == mode) return info;
    return usageModes().front();
}

// 主题跟随使用模式时(ui/theme/followMode,默认开;手选绿白 / 红黑或跟随系统即关)的主题。
inline janus::plugin::ThemeMode themeForUsageMode(UsageMode mode) {
    return usageModeInfo(mode).viewing ? janus::plugin::ThemeMode::Light
                                       : janus::plugin::ThemeMode::Dark;
}

// 未知值(更新的版本写入、手改配置)返回空:调用方按 M1 显示,但不回写覆盖。
inline std::optional<UsageMode> usageModeFromConfigId(const QString& id) {
    for (const auto& info : usageModes())
        if (id == QLatin1String(info.configId)) return info.mode;
    return std::nullopt;
}

// 模式专属工具(设计稿 B2-01 工具表;文档 03 §5.1:每模式至多 6 个,空间不足时从后
// 往前收进「更多」)。目标三选一:内建动作键(MainWindow 的 daily 动作表)、插件命令
// id(异步注册,缺席时置灰),或下拉成员列表。M1 的工具栏由可自定义的日常布局负责,
// 这里不列。
struct ModeToolItem {
    const char* title;     // nullptr = 分隔线
    const char* action;    // 内建动作键,或 nullptr;"quickSave" = 嵌入快速另存为子菜单
    const char* command;   // 插件命令 id,或 nullptr
};

struct ModeTool {
    const char* id;          // 按钮 objectName 后缀(qbTool_<id>)
    const char* title;
    const char* iconId;
    const char* action;      // 内建动作键,或 nullptr
    const char* command;     // 插件命令 id,或 nullptr
    bool        textBeside;  // false:只显示图标(撤销 / 重做)
    std::vector<ModeToolItem> menu;   // 非空:下拉按钮
    bool        dynamicText = false;  // 按钮文字跟随目标动作(阅读方向、「12 / 248」页码)
    bool        rating = false;       // 评分:工具栏上是 5 颗可点的星,收进「更多」时是子菜单
};

inline std::vector<ModeTool> modeTools(UsageMode mode) {
    switch (mode) {
    case UsageMode::Office:
        return {
            {"screenshot", QT_TRID_NOOP("截图"), "screenshot", nullptr, nullptr, true,
             {{QT_TRID_NOOP("区域截图"), nullptr, "com.janus.screenshot.capture-region"},
              {QT_TRID_NOOP("窗口截图"), nullptr, "com.janus.screenshot.capture-window"},
              {QT_TRID_NOOP("全屏截图"), nullptr, "com.janus.screenshot.capture-fullscreen"},
              {nullptr, nullptr, nullptr},
              {QT_TRID_NOOP("截屏专栏…"), "screenshotLibrary", nullptr}}},
            {"paste", QT_TRID_NOOP("粘贴"), "paste", "paste", nullptr, true, {}},
            {"annotate", QT_TRID_NOOP("标注"), "annotate", nullptr,
             "com.janus.annotation.workbench", true, {}},
            {"mosaic", QT_TRID_NOOP("马赛克"), "mosaic", nullptr,
             "com.janus.mosaic.workbench", true, {}},
            {"ocr", QT_TRID_NOOP("提取文字"), "ocr", nullptr, "com.janus.ocr.extract", true, {}},
            // B4-07:复制两项 | 两种另存 | PDF 与打印,分组之间分隔线。
            {"output", QT_TRID_NOOP("输出"), "export", nullptr, nullptr, true,
             {{QT_TRID_NOOP("复制图像"), "copyImage", nullptr},
              {QT_TRID_NOOP("复制文件"), "copyFile", nullptr},
              {nullptr, nullptr, nullptr},
              {QT_TRID_NOOP("安全另存为…"), "saveCopy", nullptr},
              {QT_TRID_NOOP("快速另存为"), "quickSave", nullptr},
              {nullptr, nullptr, nullptr},
              {QT_TRID_NOOP("图片转 PDF…"), nullptr, "com.janus.image-to-pdf.export"},
              {QT_TRID_NOOP("打印…"), "print", nullptr}}},
        };
    case UsageMode::Organize:
        return {
            {"browse", QT_TRID_NOOP("浏览"), "browse", "browse", nullptr, true, {}},
            {"compare", QT_TRID_NOOP("对比选片"), "compare", "compare", nullptr, true, {}},
            {"favorite", QT_TRID_NOOP("收藏"), "favorite", nullptr,
             "com.janus.favorites.toggle", true, {}},
            {"favorites", QT_TRID_NOOP("收藏夹"), "collection", nullptr,
             "com.janus.favorites.panel", true, {}},
            {"rating", QT_TRID_NOOP("评分"), "favorite", nullptr, nullptr, true,
             {{QT_TRID_NOOP("1 星"), "rate1", nullptr},
              {QT_TRID_NOOP("2 星"), "rate2", nullptr},
              {QT_TRID_NOOP("3 星"), "rate3", nullptr},
              {QT_TRID_NOOP("4 星"), "rate4", nullptr},
              {QT_TRID_NOOP("5 星"), "rate5", nullptr},
              {QT_TRID_NOOP("清除评分"), "rate0", nullptr}},
             false, true},
        };
    case UsageMode::Create:
        return {
            {"adjust", QT_TRID_NOOP("调色"), "adjust", nullptr, "com.janus.color-adjust.dialog",
             true, {}},
            {"filters", QT_TRID_NOOP("滤镜"), "filter", nullptr, "com.janus.filters.dialog", true, {}},
            {"ai", QT_TRID_NOOP("AI 修图"), "ai", nullptr, nullptr, true,
             {{QT_TRID_NOOP("抠图 / 移除背景…"), nullptr, "com.janus.ai-matting.remove-background"},
              {QT_TRID_NOOP("AI 超分辨率…"), nullptr, "com.janus.ai-upscale.dialog"},
              {QT_TRID_NOOP("AI 消除…"), nullptr, "com.janus.ai-inpaint.dialog"}}},
            {"beforeAfter", QT_TRID_NOOP("前后对比"), "compare", "beforeAfter", nullptr, true, {}},
            {"undo", QT_TRID_NOOP("撤销"), "undo", "undo", nullptr, false, {}},
            {"redo", QT_TRID_NOOP("重做"), "redo", "redo", nullptr, false, {}},
            {"save", QT_TRID_NOOP("安全另存"), "save", "saveCopy", nullptr, true, {}},
        };
    case UsageMode::Reader:
        return {
            {"openBook", QT_TRID_NOOP("打开书册"), "book", "openBook", nullptr, true, {}},
            {"dualPage", QT_TRID_NOOP("双页阅读"), "book-spread", "dualPage", nullptr, true, {}},
            {"readDir", QT_TRID_NOOP("阅读方向"), "reading-dir", "readDirection", nullptr, true, {},
             true},
            {"coverAlone", QT_TRID_NOOP("封面单页"), "cover", "coverAlone", nullptr, true, {}},
            {"goToPage", QT_TRID_NOOP("页码"), "", "goToPage", nullptr, true, {}, true},
        };
    case UsageMode::Batch:
        return {
            {"browse", QT_TRID_NOOP("浏览"), "browse", "browse", nullptr, true, {}},
            {"batch", QT_TRID_NOOP("批量处理"), "batch", nullptr, "com.janus.batch.dialog", true, {}},
            {"convert", QT_TRID_NOOP("格式转换"), "convert", nullptr, "com.janus.convert.dialog",
             true, {}},
            {"watermark", QT_TRID_NOOP("添加水印"), "watermark", nullptr,
             "com.janus.watermark.dialog", true, {}},
            {"pdf", QT_TRID_NOOP("图片转 PDF"), "pdf", nullptr, "com.janus.image-to-pdf.export",
             true, {}},
            {"collage", QT_TRID_NOOP("图片拼接"), "collage", nullptr, "com.janus.collage.create",
             true, {}},
        };
    case UsageMode::Daily:
        break;
    }
    return {};
}

// 可加进本模式工具栏、默认隐藏的工具(设计稿 B2-06「隐藏的工具」列):在自定义
// 工具栏里显示出来才上工具栏;平时仍可从菜单、「更多」和 Ctrl+K 找到。
inline std::vector<ModeTool> modeExtraTools(UsageMode mode) {
    switch (mode) {
    case UsageMode::Office:
        return {
            {"screenshotLibrary", QT_TRID_NOOP("截屏专栏"), "collection", "screenshotLibrary",
             nullptr, true, {}},
            {"qrcode", QT_TRID_NOOP("识别二维码"), "ocr", nullptr, "com.janus.qrcode.recognize",
             true, {}},
        };
    case UsageMode::Create:
        return {
            {"autoEnhance", QT_TRID_NOOP("自动增强"), "enhance", nullptr, nullptr, true,
             {{QT_TRID_NOOP("自动增强（Retinex）"), nullptr, "com.janus.auto-enhance.retinex"},
              {QT_TRID_NOOP("自动增强（CLAHE）"), nullptr, "com.janus.auto-enhance.clahe"},
              {QT_TRID_NOOP("自动白平衡（灰世界）"), nullptr, "com.janus.auto-enhance.gray-world"}}},
            {"redeye", QT_TRID_NOOP("红眼消除"), "redeye", nullptr, "com.janus.redeye.fix", true, {}},
            {"frame", QT_TRID_NOOP("加边框"), "border", nullptr, "com.janus.frame.dialog", true, {}},
            {"watermark", QT_TRID_NOOP("添加水印"), "watermark", nullptr,
             "com.janus.watermark.dialog", true, {}},
            {"collage", QT_TRID_NOOP("图片拼接"), "collage", nullptr, "com.janus.collage.create",
             true, {}},
            {"palette", QT_TRID_NOOP("调色板提取"), "palette", nullptr, "com.janus.palette.extract",
             true, {}},
        };
    default:
        break;
    }
    return {};
}

// 画布右键的模式动作(设计稿 B2-09:固定编辑区段之后,每模式至多 3 项)。只列已有
// 命令的项;与右键菜单固定区段重复的(如「安全另存为」)不再列。
inline std::vector<ModeToolItem> modeContextActions(UsageMode mode) {
    switch (mode) {
    case UsageMode::Office:
        return {{QT_TRID_NOOP("复制图像"), "copyImage", nullptr},
                {QT_TRID_NOOP("图片转 PDF…"), nullptr, "com.janus.image-to-pdf.export"}};
    case UsageMode::Organize:
        return {{QT_TRID_NOOP("收藏"), nullptr, "com.janus.favorites.toggle"},
                {QT_TRID_NOOP("浏览"), "browse", nullptr},
                {QT_TRID_NOOP("对比选片"), "compare", nullptr}};
    case UsageMode::Create:
        return {{QT_TRID_NOOP("前后对比"), "beforeAfter", nullptr},
                {QT_TRID_NOOP("调色"), nullptr, "com.janus.color-adjust.dialog"}};
    case UsageMode::Reader:
        return {{QT_TRID_NOOP("双页阅读"), "dualPage", nullptr},
                {QT_TRID_NOOP("跳页…"), "goToPage", nullptr}};
    case UsageMode::Batch:
        return {{QT_TRID_NOOP("批量处理"), nullptr, "com.janus.batch.dialog"},
                {QT_TRID_NOOP("格式转换"), nullptr, "com.janus.convert.dialog"},
                {QT_TRID_NOOP("图片转 PDF…"), nullptr, "com.janus.image-to-pdf.export"}};
    case UsageMode::Daily:
        break;
    }
    return {};
}

// B11-T4 / R31: 复制内置模式生成个人模式时,保留原模式默认工具在前,并把跨模式常用工具
// 放进默认隐藏池供用户自由增删,内置模式自身的工具目录保持不变。
inline std::vector<ModeTool> customModeTools(UsageMode baseMode) {
    if (baseMode == UsageMode::Daily) return {};
    std::vector<ModeTool> result = modeTools(baseMode);
    QSet<QString> seen;
    for (const ModeTool& t : result) seen.insert(QLatin1String(t.id));
    for (ModeTool& extra : modeExtraTools(baseMode)) {
        const QString id = QLatin1String(extra.id);
        if (seen.contains(id)) continue;
        seen.insert(id);
        result.push_back(std::move(extra));
    }
    for (const UsageMode other : {UsageMode::Office, UsageMode::Organize, UsageMode::Create,
                                  UsageMode::Reader, UsageMode::Batch}) {
        if (other == baseMode) continue;
        for (ModeTool& tool : modeTools(other)) {
            const QString id = QLatin1String(tool.id);
            if (seen.contains(id)) continue;
            seen.insert(id);
            result.push_back(std::move(tool));
        }
        for (ModeTool& extra : modeExtraTools(other)) {
            const QString id = QLatin1String(extra.id);
            if (seen.contains(id)) continue;
            seen.insert(id);
            result.push_back(std::move(extra));
        }
    }
    return result;
}

inline ToolbarCatalog customModeToolbarCatalog(UsageMode baseMode) {
    if (baseMode == UsageMode::Daily) return DailyToolbarLayoutModel::customDailyCatalog();
    QSet<QString> defaultVisible;
    for (const ModeTool& t : modeTools(baseMode)) defaultVisible.insert(QLatin1String(t.id));
    ToolbarCatalog catalog;
    for (const ModeTool& t : customModeTools(baseMode)) {
        const QString id = QLatin1String(t.id);
        catalog.known.append(id);
        if (!defaultVisible.contains(id)) catalog.defaultHidden.append(id);
    }
    return catalog;
}

struct CustomUsageMode {
    QString id;
    QString name;
    UsageMode baseMode = UsageMode::Daily;
    bool viewing = true;
    DailyToolbarLayout layout;
};

class CustomUsageModeStore final {
public:
    static constexpr int kMaxModes = 32;
    static constexpr int kMaxNameLength = 48;

    static bool isValidId(const QString& id) {
        if (!id.startsWith(QLatin1String("custom."))) return false;
        const QStringView suffix = QStringView{id}.mid(7);
        if (suffix.isEmpty() || suffix.size() > 40) return false;
        for (const QChar ch : suffix) {
            const ushort u = ch.unicode();
            const bool ok = (u >= 'a' && u <= 'z') || (u >= '0' && u <= '9')
                         || u == '_' || u == '-';
            if (!ok) return false;
        }
        return true;
    }

    static QString sanitizeName(const QString& raw) {
        QString cleaned = raw.simplified();
        if (cleaned.size() > kMaxNameLength) cleaned.truncate(kMaxNameLength);
        return cleaned.trimmed();
    }

    static QString nextId(const QList<CustomUsageMode>& existing) {
        QSet<QString> taken;
        for (const auto& item : existing) taken.insert(item.id);
        for (int n = 1; n <= 9999; ++n) {
            const QString candidate = QStringLiteral("custom.%1").arg(n);
            if (!taken.contains(candidate)) return candidate;
        }
        return {};
    }

    static const CustomUsageMode* findById(const QList<CustomUsageMode>& modes, const QString& id) {
        for (const auto& m : modes)
            if (m.id == id) return &m;
        return nullptr;
    }

    static QList<CustomUsageMode> fromVariant(const QVariant& raw) {
        QList<CustomUsageMode> result;
        if (raw.metaType().id() != QMetaType::QVariantList) return result;
        QSet<QString> seenIds;
        for (const QVariant& item : raw.toList()) {
            if (result.size() >= kMaxModes) break;
            if (item.metaType().id() != QMetaType::QVariantMap) continue;
            const QVariantMap map = item.toMap();
            const QString id = map.value(QStringLiteral("id")).toString();
            if (!isValidId(id) || seenIds.contains(id)) continue;
            const QString name = sanitizeName(map.value(QStringLiteral("name")).toString());
            if (name.isEmpty()) continue;
            const auto base = usageModeFromConfigId(
                map.value(QStringLiteral("baseMode")).toString());
            if (!base.has_value()) continue;
            CustomUsageMode mode;
            mode.id = id;
            mode.name = name;
            mode.baseMode = *base;
            const QVariant viewingVar = map.value(QStringLiteral("viewing"));
            mode.viewing = viewingVar.metaType().id() == QMetaType::Bool
                ? viewingVar.toBool() : usageModeInfo(*base).viewing;
            mode.layout = DailyToolbarLayoutModel::fromVariant(
                map.value(QStringLiteral("layout")).toMap(),
                customModeToolbarCatalog(*base));
            seenIds.insert(id);
            result.append(std::move(mode));
        }
        return result;
    }

    static QVariantList toVariant(const QList<CustomUsageMode>& modes) {
        QVariantList out;
        QSet<QString> seenIds;
        for (const auto& mode : modes) {
            if (out.size() >= kMaxModes) break;
            if (!isValidId(mode.id) || seenIds.contains(mode.id)) continue;
            const QString name = sanitizeName(mode.name);
            if (name.isEmpty()) continue;
            seenIds.insert(mode.id);
            QVariantMap entry;
            entry.insert(QStringLiteral("schemaVersion"), 1);
            entry.insert(QStringLiteral("id"), mode.id);
            entry.insert(QStringLiteral("name"), name);
            entry.insert(QStringLiteral("baseMode"),
                         QLatin1String(usageModeInfo(mode.baseMode).configId));
            entry.insert(QStringLiteral("viewing"), mode.viewing);
            entry.insert(QStringLiteral("layout"),
                         DailyToolbarLayoutModel::toVariant(
                             mode.layout, customModeToolbarCatalog(mode.baseMode)));
            out.append(entry);
        }
        return out;
    }
};

inline janus::plugin::ThemeMode themeForStoredUsageMode(const QString& storedId,
                                                        const QList<CustomUsageMode>& customs) {
    if (const auto builtin = usageModeFromConfigId(storedId))
        return themeForUsageMode(*builtin);
    if (const auto* custom = CustomUsageModeStore::findById(customs, storedId))
        return custom->viewing ? janus::plugin::ThemeMode::Light
                               : janus::plugin::ThemeMode::Dark;
    return themeForUsageMode(UsageMode::Daily);
}

}  // namespace janus::ui
