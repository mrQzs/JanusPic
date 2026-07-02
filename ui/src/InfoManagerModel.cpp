#include "InfoManagerModel.h"

#include <QSet>

#include <QFileInfo>
#include <QMap>

namespace janus::ui {

namespace {

// 自 ImagePropertiesDialog 迁入：已知 tag → 中文标签；GPS 与 IFD0 的 tag 号
// 空间重叠（如 0x0001），故 GPS 组先按组判定。
QString friendlyLabel(const janus::core::ExifEntryInfo& e) {
    using janus::core::ExifGroup;
    if (e.group == ExifGroup::Gps) {
        switch (e.tag) {
        case 0x0002: return QStringLiteral("GPS 纬度");
        case 0x0004: return QStringLiteral("GPS 经度");
        default:     return e.key;
        }
    }
    switch (e.tag) {
    case 0x010F: return QStringLiteral("相机制造商");
    case 0x0110: return QStringLiteral("相机型号");
    case 0x0112: return QStringLiteral("方向");
    case 0x0131: return QStringLiteral("软件");
    case 0x9003: return QStringLiteral("拍摄时间");
    case 0x829A: return QStringLiteral("曝光时间");
    case 0x829D: return QStringLiteral("光圈");
    case 0x8827: return QStringLiteral("ISO");
    case 0x920A: return QStringLiteral("焦距");
    case 0xA432: return QStringLiteral("镜头规格");
    case 0xA433: return QStringLiteral("镜头制造商");
    case 0xA434: return QStringLiteral("镜头型号");
    default:     return e.key;
    }
}

// 时间桶 → 列文本：今/昨 时分；本周 周几+时分；更早 完整日期。无效给空。
QString histTimeText(const QDateTime& dt, HistoryBucket b) {
    if (!dt.isValid()) return {};
    switch (b) {
    case HistoryBucket::Today:
    case HistoryBucket::Yesterday: return dt.toString(QStringLiteral("HH:mm"));
    case HistoryBucket::ThisWeek:  return dt.toString(QStringLiteral("ddd HH:mm"));
    case HistoryBucket::Earlier:   return dt.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    }
    return {};
}

}  // namespace

QVector<PropertyGroup> groupImageProperties(const QString& fileName,
                                            const janus::core::ImageMetadata& meta) {
    using janus::core::ExifGroup;
    // 设计 P10:曝光独立组(曝光时间/光圈/ISO/曝光补偿/测光/焦距),
    // 不动 core 分组,从相机组按 tag 抽出。
    static const QSet<quint16> kExposureTags = {
        0x829A /*曝光时间*/, 0x829D /*光圈*/, 0x8827 /*ISO*/,
        0x9204 /*曝光补偿*/, 0x9207 /*测光模式*/, 0x9209 /*闪光灯*/,
        0x920A /*焦距*/,
    };
    struct Section { ExifGroup group; const char16_t* title; };
    static constexpr Section kSections[] = {
        {ExifGroup::Basic,  u"基本"},
        {ExifGroup::Camera, u"相机"},
        {ExifGroup::Camera, u"曝光"},   // 同源 Camera,按 tag 拆分
        {ExifGroup::Lens,   u"镜头"},
        {ExifGroup::Gps,    u"GPS"},
        {ExifGroup::Misc,   u"杂项"},
    };
    QVector<PropertyGroup> groups;
    for (const auto& sec : kSections) {
        PropertyGroup g;
        g.title = QString::fromUtf16(sec.title);
        const bool exposureSection = g.title == QStringLiteral("曝光");
        if (sec.group == ExifGroup::Basic)
            g.rows.push_back({QStringLiteral("文件名"), fileName, false});
        if (!meta.isEmpty()) {
            for (const auto& e : meta.all) {
                if (e.group != sec.group) continue;
                const bool isExposure = kExposureTags.contains(e.tag);
                if (exposureSection != isExposure) continue;
                g.rows.push_back({friendlyLabel(e), e.value, true});
            }
        }
        if (!g.rows.isEmpty())
            groups.push_back(g);
    }
    return groups;
}

QStringList deriveTags(const janus::core::ImageMetadata& meta, const QString& fileName) {
    QStringList tags;
    const QString suffix = QFileInfo(fileName).suffix().toUpper();
    if (!suffix.isEmpty())
        tags << (suffix == QStringLiteral("JPG") ? QStringLiteral("JPEG") : suffix);
    if (!meta.gpsLatitude.isEmpty() || !meta.gpsLongitude.isEmpty())
        tags << QStringLiteral("含 GPS");
    return tags;
}

QString formatFileSize(qint64 bytes) {
    constexpr double K = 1024.0;
    if (bytes < static_cast<qint64>(K)) return QStringLiteral("%1 B").arg(bytes);
    double v = bytes / K;
    if (v < K) return QStringLiteral("%1 KB").arg(v, 0, 'f', 1);
    v /= K;
    if (v < K) return QStringLiteral("%1 MB").arg(v, 0, 'f', 1);
    v /= K;
    return QStringLiteral("%1 GB").arg(v, 0, 'f', 1);
}

HistoryBucket historyBucketOf(const QDateTime& when, const QDate& today) {
    if (!when.isValid()) return HistoryBucket::Earlier;
    const qint64 days = when.date().daysTo(today);
    if (days <= 0) return HistoryBucket::Today;       // 含异常未来时间
    if (days == 1) return HistoryBucket::Yesterday;
    if (days <= 7) return HistoryBucket::ThisWeek;
    return HistoryBucket::Earlier;
}

QVector<HistoryGroup> groupRecent(const QList<janus::core::RecentEntry>& entries,
                                  const QDate& today) {
    struct Def { HistoryBucket bucket; const char16_t* title; };
    static constexpr Def kDefs[] = {
        {HistoryBucket::Today,     u"今天"},
        {HistoryBucket::Yesterday, u"昨天"},
        {HistoryBucket::ThisWeek,  u"本周"},
        {HistoryBucket::Earlier,   u"更早"},
    };
    QVector<HistoryGroup> groups;
    for (const auto& def : kDefs) {
        HistoryGroup g;
        g.bucket = def.bucket;
        g.title = QString::fromUtf16(def.title);
        for (const auto& e : entries) {
            if (e.path.isEmpty()) continue;
            if (historyBucketOf(e.lastOpened, today) != def.bucket) continue;
            HistoryRow row;
            row.path = e.path;
            row.fileName = QFileInfo(e.path).fileName();
            row.timeText = histTimeText(e.lastOpened, def.bucket);
            g.rows.push_back(row);
        }
        if (!g.rows.isEmpty())
            groups.push_back(g);
    }
    return groups;
}

QString pluginStateText(janus::plugin::PluginState state) {
    using janus::plugin::PluginState;
    switch (state) {
    case PluginState::Unloaded:    return QStringLiteral("未加载");
    case PluginState::Loaded:      return QStringLiteral("已加载");
    case PluginState::Initialized: return QStringLiteral("已启用");
    case PluginState::Active:      return QStringLiteral("运行中");
    case PluginState::Error:       return QStringLiteral("错误");
    }
    return QStringLiteral("未知");
}

QVector<PluginGroup> groupPluginsByTier(const QList<janus::plugin::PluginEntry>& entries) {
    QMap<int, PluginGroup> byTier;   // QMap 按 key 升序
    for (const auto& e : entries) {
        PluginGroup& g = byTier[e.metadata.tier];
        g.tier = e.metadata.tier;
        if (g.title.isEmpty())
            g.title = QStringLiteral("Tier %1").arg(e.metadata.tier);
        PluginRow row;
        row.id          = e.metadata.id;
        row.name        = e.metadata.name.isEmpty() ? e.metadata.id : e.metadata.name;
        row.version     = e.metadata.version;
        row.author      = e.metadata.author;
        row.category    = e.metadata.category;
        row.statusText  = pluginStateText(e.state);
        row.error       = e.error;
        row.libraryPath = e.libraryPath;
        row.enabled     = e.enabled;
        g.rows.push_back(row);
    }
    QVector<PluginGroup> groups;
    for (auto it = byTier.cbegin(); it != byTier.cend(); ++it)
        groups.push_back(it.value());
    return groups;
}

}  // namespace janus::ui
