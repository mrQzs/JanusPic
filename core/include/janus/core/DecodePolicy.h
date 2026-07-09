#pragma once

#include <QSize>
#include <QtGlobal>

namespace janus::core {

// R1/T2.1:解码决策——读头后、解码前决定目标尺寸(header-only 纯函数,
// 全边界由 tDecodePolicy 钉死)。
// - full 无效 → FullSize(交 registry 回退链判定)
// - w×h 超 hardMaxPixels(默认 512MP,qint64 乘法防溢出)→ Reject
//   (负缓存 + 明确错误态,防手工巨幅头 OOM)
// - 两维均 > 2× 视口物理像素 → 逐级 /2 至任一维贴合(保 2 倍放大余量;
//   任一维贴合即停,防窄长图过度降采样)
// - viewport 空(hint 未喂)→ FullSize,行为向后兼容
inline constexpr qint64 kHardMaxDecodePixels = 536'870'912;   // 512MP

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
