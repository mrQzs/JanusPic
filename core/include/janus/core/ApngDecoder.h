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
// 画布 ≤32MP;峰值总闸 (帧数+5)×画布×4B ≤512MB(输出帧表+画布+
// PREVIOUS+16bpc 原始帧 2 单位+转换帧,三审高1 记账;叠加字节侧
// ≤192MB,单任务峰值硬上界 ≈704MB);单帧重组 PNG ≤64MB;结构状态机
// 规范级(IEND 收尾无尾随/必须有 IDAT/fcTL 不得先于 acTL/未知关键块与
// 重复 IHDR 拒/PLTE/tRNS 不得晚于帧数据);所有被消费块校源 CRC
// (IHDR/acTL/fcTL/fdAT/IDAT/PLTE/tRNS/IEND,三审中2);fcTL 几何越出
// 画布拒绝;序列号须 0 起连续;dispose/blend 枚举越界拒绝。
// 数值契约(二审中3):delay_den==0 按 100;delayMs=⌊1000·num/den⌋
// (0 合法,播放端钳最小间隔);num_plays>INT_MAX 钳为 INT_MAX。
struct ApngFrame {
    QImage image;      // 完整画布快照(ARGB32)
    int    delayMs = 0;   // 原始延时(0 合法;播放端负责钳最小间隔)
};

struct ApngResult {
    QVector<ApngFrame> frames;
    int loopCount = 0;   // 0 = 无限循环
    // S-SETTINGS 确认轮修正:任一帧真含透明像素(worker 内随组帧早退实测,
    // 供画布棋盘格垫底判定)——GUI 线程不再为此全帧扫描;合成序列的调用方
    // (测试等)自行按帧内容置位。
    bool anyFrameHasAlpha = false;
    bool valid() const { return !frames.isEmpty(); }
};

// data 为整文件字节(调用方须在读取前做大小门禁,见设计 §6:worker 内
// 先查 size 再限量读,GUI 线程不得构造整文件快照)。失败/越限返回 invalid。
// cancel 非空时在预解析块循环、每帧重组前、fromData 前检查(二审高4 +
// 三审高2),置位即尽早返回 invalid。生命周期契约:指针须在整个调用期
// 有效——调用方以 shared_ptr 令牌由 worker 闭包共同持有,每任务独立、
// 永不复位复用(设计 §3.1 单槽状态机)。
JANUS_CORE_API ApngResult decodeApng(const QByteArray& data,
                                     const std::atomic<bool>* cancel = nullptr);

// 按块边界流式嗅探:acTL 先于 IDAT 出现 → true。探测预算 ≤64 块且累计
// 偏移 ≤4MB(设计 §3.3,超预算按非动画,已声明取舍);畸形/截断 → false。
JANUS_CORE_API bool isApng(QIODevice& io);

}  // namespace janus::core
