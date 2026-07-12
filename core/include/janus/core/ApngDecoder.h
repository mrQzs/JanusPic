#pragma once

#include "janus/core/janus_core_export.h"

#include <QImage>
#include <QVector>

#include <atomic>

class QByteArray;
class QIODevice;

namespace janus::core {

// F18 片2:APNG 块级组帧解码器(设计 docs/design/F18-animated-image-playback.md
// §3.1/§6)。不自解像素:acTL/fcTL/fdAT 容器解析后逐帧重组为独立 PNG 交
// QImage::fromData(Qt 内建解码),按 dispose/blend 在透明画布上合成。
// 输出帧=完整合成画布(消费方无需理解增量语义)。
//
// 安全契约:输入不可信,任一越限返回 invalid(调用方回退首帧静显)——
// 整文件 ≤64MB;块数 ≤8192;实际 fcTL 数与 acTL 声明相等且 ≤1024;
// 画布 ≤32MP;峰值总闸 (帧数+3)×画布×4B ≤512MB(输出帧表+画布+子帧
// +PREVIOUS 快照,二审高3);单帧重组 PNG ≤64MB;控制块(IHDR/acTL/
// fcTL/fdAT)CRC 校验;fcTL 几何越出画布拒绝;序列号须 0 起连续;
// dispose/blend 枚举越界拒绝;孤立 fdAT/无数据 fcTL 拒绝。
// 数值契约(二审中3):delay_den==0 按 100;delayMs=⌊1000·num/den⌋
// (0 合法,播放端钳最小间隔);num_plays>INT_MAX 钳为 INT_MAX。
struct ApngFrame {
    QImage image;      // 完整画布快照(ARGB32)
    int    delayMs = 0;   // 原始延时(0 合法;播放端负责钳最小间隔)
};

struct ApngResult {
    QVector<ApngFrame> frames;
    int loopCount = 0;   // 0 = 无限循环
    bool valid() const { return !frames.isEmpty(); }
};

// data 为整文件字节(调用方须在读取前做大小门禁,见设计 §6:worker 内
// 先查 size 再限量读,GUI 线程不得构造整文件快照)。失败/越限返回 invalid。
// cancel 非空时逐帧检查(二审高4 协作式取消),置位即尽早返回 invalid。
JANUS_CORE_API ApngResult decodeApng(const QByteArray& data,
                                     const std::atomic<bool>* cancel = nullptr);

// 按块边界流式嗅探:acTL 先于 IDAT 出现 → true。探测预算 ≤64 块且累计
// 偏移 ≤4MB(设计 §3.3,超预算按非动画,已声明取舍);畸形/截断 → false。
JANUS_CORE_API bool isApng(QIODevice& io);

}  // namespace janus::core
