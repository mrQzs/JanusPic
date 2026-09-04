#pragma once

#include <QSize>
#include <QtGlobal>

namespace janus::core {

// R1/T2.1:解码决策——读头后、解码前决定目标尺寸(header-only 纯函数,
// 全边界由 tDecodePolicy 钉死)。
// - full 无效 → FullSize(交 registry 回退链判定)
// - w×h 超 hardMaxPixels(默认由 1GiB 峰值预算 / 8Bpp 推导)→ Reject
//   (负缓存 + 明确错误态,防手工巨幅头 OOM)
// - 两维均 > 2× 视口物理像素 → 逐级 /2 至任一维贴合(保 2 倍放大余量;
//   任一维贴合即停,防窄长图过度降采样)
// - viewport 空(hint 未喂)→ FullSize,行为向后兼容
// 解码的实际峰值往往同时包含 codec 中间缓冲和 QImage。仅限像素数
// 会使 RGBA64/float 路径在通过护栏后仍申请数 GiB。所有源共用这个
// 单任务工作集预算，各 codec 按自身峰值 Bpp 换算像素上限。
inline constexpr qint64 kMaxDecodeWorkingSetBytes = qint64(1) << 30;   // 1 GiB
inline constexpr qint64 kMaxThumbnailFallbackBytes = qint64(256) << 20; // 256 MiB
inline constexpr qint64 kDefaultDecodePeakBytesPerPixel = 8;
inline constexpr qint64 kHardMaxDecodePixels =
    kMaxDecodeWorkingSetBytes / kDefaultDecodePeakBytesPerPixel;       // 128MP

inline constexpr qint64 maxPixelsForDecodeCost(
    qint64 peakBytesPerPixel, qint64 fixedBytes = 0,
    qint64 budgetBytes = kMaxDecodeWorkingSetBytes) noexcept {
    return peakBytesPerPixel > 0 && fixedBytes >= 0 && budgetBytes > fixedBytes
        ? (budgetBytes - fixedBytes) / peakBytesPerPixel
        : 0;
}

// 先除后比，避免 pixels * Bpp 在恶意尺寸下溢出。无效尺寸不能作为
// 可分配尺寸放行（chooseTarget 保留旧的元数据回退语义）。
inline constexpr bool fitsDecodeWorkingSet(
    QSize size, qint64 peakBytesPerPixel, qint64 fixedBytes = 0,
    qint64 budgetBytes = kMaxDecodeWorkingSetBytes) noexcept {
    if (size.width() <= 0 || size.height() <= 0) return false;
    const qint64 maxPixels =
        maxPixelsForDecodeCost(peakBytesPerPixel, fixedBytes, budgetBytes);
    if (maxPixels <= 0) return false;
    const qint64 pixels = qint64(size.width()) * qint64(size.height());
    return pixels <= maxPixels;
}

struct DecodeDecision {
    enum Action { FullSize, Scaled, Reject };
    Action action = FullSize;
    QSize  target;   // 仅 Scaled 有效
};

inline DecodeDecision chooseTarget(QSize full, QSize viewportPhysPx,
                                   qint64 hardMaxPixels = kHardMaxDecodePixels) {
    if (full.width() <= 0 || full.height() <= 0) return {DecodeDecision::FullSize, {}};
    const qint64 pixels = qint64(full.width()) * qint64(full.height());
    if (pixels > hardMaxPixels) return {DecodeDecision::Reject, {}};
    if (viewportPhysPx.width() <= 0 || viewportPhysPx.height() <= 0)
        return {DecodeDecision::FullSize, {}};

    QSize target = full;
    // qint64 比较:超大 viewport 值下 int*2 有符号溢出 UB(Codex 复核低级项)。
    const qint64 budgetW = qint64(viewportPhysPx.width()) * 2;
    const qint64 budgetH = qint64(viewportPhysPx.height()) * 2;
    int halvings = 0;
    while (qint64(target.width()) > budgetW && qint64(target.height()) > budgetH) {
        target = {target.width() / 2, target.height() / 2};
        ++halvings;
    }
    if (halvings == 0) return {DecodeDecision::FullSize, {}};
    // 奇数逐级整除会累计纵横比漂移(1001×301 链上偏差可见)——最终目标
    // 按原图比例从宽度重推高度(Codex 复核低级项;setScaledSize 不保比例,
    // 目标必须自身无形变)。
    const int w = target.width();
    const int h = qMax(1, int((qint64(w) * full.height() + full.width() / 2) / full.width()));
    return {DecodeDecision::Scaled, QSize(w, qMax(1, h))};
}

}  // namespace janus::core
