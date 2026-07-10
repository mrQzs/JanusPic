#pragma once

// janus::imgkernel — k-means++ 聚类(T11 片5,设计 §2.2③/§3)。
// 语义对齐旧 cv::kmeans 调用点(KMEANS_PP_CENTERS + attempts +
// TermCriteria(EPS+MAX_ITER)):PP 种子含 cv generateCentersPP 同款
// SPP_TRIALS=3 贪心(每新中心 3 次 D² 加权试验取剩余 D² 最小);
// iters=迭代上限,eps=中心位移早停阈(欧氏),restarts 次独立重启取
// SSE 最优。RNG 为固定种子 xorshift——比 cv 进程级 theRNG 更强的
// 确定性,同参调用结果逐位可复现。空簇按 cv 风格从最大簇迁「离该簇
// 均值最远」的点(即时更新双方计数);全同点无法平衡时保留 count=0
// (调用方过滤)。pts 空或 k<1 返回空;k 超点数自动收缩。

#include <QVector>
#include <QVector3D>

#include <span>

namespace janus::imgkernel {

struct KmeansResult {
    QVector<QVector3D> centers;   // ≤k 个(与 counts 一一对应)
    QVector<int> counts;          // 各簇样本数(可含 0,调用方过滤)
};

KmeansResult kmeansPP(std::span<const QVector3D> pts, int k, int iters,
                      double eps, int restarts, quint32 seed);

}  // namespace janus::imgkernel
