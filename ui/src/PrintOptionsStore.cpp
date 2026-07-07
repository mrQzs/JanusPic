#include "PrintOptionsStore.h"

#include "janus/base/ConfigStore.h"

#include <QMetaType>

#include <algorithm>
#include <array>

namespace janus::ui {

using janus::base::IConfigStore;
using print_layout::LayoutMode;
using print_layout::ScaleMode;
using Options = PrintPreviewDialog::Options;

namespace {

// 读整数：缺键/非数/越界回退 fallback（fallback 本身也钳到 [lo, hi]）。
int readInt(const IConfigStore& cfg, const QString& key, int fallback,
            int lo, int hi) {
    bool ok = false;
    const int v = cfg.get(key, fallback).toInt(&ok);
    if (!ok || v < lo || v > hi) return std::clamp(fallback, lo, hi);
    return v;
}

// 读浮点：同上，用于边距 / 间距 / 自定义缩放。
double readDouble(const IConfigStore& cfg, const QString& key, double fallback,
                  double lo, double hi) {
    bool ok = false;
    const double v = cfg.get(key, fallback).toDouble(&ok);
    if (!ok || v < lo || v > hi) return std::clamp(fallback, lo, hi);
    return v;
}

// 严格布尔：原生 bool 直接用；INI/字符串后端存 bool 会读回 "true"/"false"
// 或 "1"/"0"，只接受这些明确字面量；其它类型/垃圾字符串回退 fallback（对
// 默认为 true 的 rotateToFit/centered/collate 尤其重要）。
bool readBool(const IConfigStore& cfg, const QString& key, bool fallback) {
    const QVariant v = cfg.get(key, fallback);
    if (v.typeId() == QMetaType::Bool) return v.toBool();
    const QString s = v.toString().trimmed();
    if (s.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0
        || s == QLatin1String("1"))
        return true;
    if (s.compare(QLatin1String("false"), Qt::CaseInsensitive) == 0
        || s == QLatin1String("0"))
        return false;
    return fallback;
}

// 多版每页张数只允许 UI 提供的离散档，异常值回退 fallback；fallback 本身
// 非法时再退到安全档 4（避免 nupGrid 拿到非法档导致版式网格错乱）。
int readNup(const IConfigStore& cfg, const QString& key, int fallback) {
    static constexpr std::array<int, 5> kNups{2, 4, 6, 9, 16};
    const auto isDiscrete = [](int n) {
        return std::find(kNups.begin(), kNups.end(), n) != kNups.end();
    };
    const int safe = isDiscrete(fallback) ? fallback : 4;
    bool ok = false;
    const int v = cfg.get(key, safe).toInt(&ok);
    return (ok && isDiscrete(v)) ? v : safe;
}

}  // namespace

Options loadPrintOptions(const IConfigStore& cfg, const QString& prefix,
                         const Options& fb) {
    const auto k = [&](const char* name) {
        return prefix + QLatin1String(name);
    };
    Options o;
    o.paperIndex     = readInt(cfg, k("paperIndex"), fb.paperIndex,
                               0, PrintPreviewDialog::kPaperCount - 1);
    o.landscape      = readBool(cfg, k("landscape"), fb.landscape);
    o.borderless     = readBool(cfg, k("borderless"), fb.borderless);
    o.layout         = static_cast<LayoutMode>(
        readInt(cfg, k("layout"), int(fb.layout), 0, 2));
    o.nupCount       = readNup(cfg, k("nupCount"), fb.nupCount);
    o.contactColumns = readInt(cfg, k("contactColumns"), fb.contactColumns, 2, 8);
    o.gapMm          = readDouble(cfg, k("gapMm"), fb.gapMm, 0.0, 12.0);
    o.rotateToFit    = readBool(cfg, k("rotateToFit"), fb.rotateToFit);
    o.scale          = static_cast<ScaleMode>(
        readInt(cfg, k("scale"), int(fb.scale), 0, 3));
    o.customPercent  = readDouble(cfg, k("customPercent"), fb.customPercent,
                                  10.0, 200.0);
    o.centered       = readBool(cfg, k("centered"), fb.centered);
    o.marginTop      = readDouble(cfg, k("marginTop"), fb.marginTop, 0.0, 60.0);
    o.marginLeft     = readDouble(cfg, k("marginLeft"), fb.marginLeft, 0.0, 60.0);
    o.marginRight    = readDouble(cfg, k("marginRight"), fb.marginRight, 0.0, 60.0);
    o.marginBottom   = readDouble(cfg, k("marginBottom"), fb.marginBottom, 0.0, 60.0);
    o.copies         = readInt(cfg, k("copies"), fb.copies, 1, 99);
    o.collate        = readBool(cfg, k("collate"), fb.collate);
    o.reverse        = readBool(cfg, k("reverse"), fb.reverse);
    o.grayscale      = readBool(cfg, k("grayscale"), fb.grayscale);
    o.sharpen        = readInt(cfg, k("sharpen"), fb.sharpen, 0, 2);
    o.markCrop       = readBool(cfg, k("markCrop"), fb.markCrop);
    o.markName       = readBool(cfg, k("markName"), fb.markName);
    o.markNum        = readBool(cfg, k("markNum"), fb.markNum);
    return o;
}

void savePrintOptions(IConfigStore& cfg, const Options& o,
                      const QString& prefix) {
    const auto k = [&](const char* name) {
        return prefix + QLatin1String(name);
    };
    cfg.set(k("paperIndex"), o.paperIndex);
    cfg.set(k("landscape"), o.landscape);
    cfg.set(k("borderless"), o.borderless);
    cfg.set(k("layout"), int(o.layout));
    cfg.set(k("nupCount"), o.nupCount);
    cfg.set(k("contactColumns"), o.contactColumns);
    cfg.set(k("gapMm"), o.gapMm);
    cfg.set(k("rotateToFit"), o.rotateToFit);
    cfg.set(k("scale"), int(o.scale));
    cfg.set(k("customPercent"), o.customPercent);
    cfg.set(k("centered"), o.centered);
    cfg.set(k("marginTop"), o.marginTop);
    cfg.set(k("marginLeft"), o.marginLeft);
    cfg.set(k("marginRight"), o.marginRight);
    cfg.set(k("marginBottom"), o.marginBottom);
    cfg.set(k("copies"), o.copies);
    cfg.set(k("collate"), o.collate);
    cfg.set(k("reverse"), o.reverse);
    cfg.set(k("grayscale"), o.grayscale);
    cfg.set(k("sharpen"), o.sharpen);
    cfg.set(k("markCrop"), o.markCrop);
    cfg.set(k("markName"), o.markName);
    cfg.set(k("markNum"), o.markNum);
}

}  // namespace janus::ui
