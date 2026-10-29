#pragma once

#include "LensDatabase.h"

#include <QImage>

#include <atomic>

namespace lens {

struct Settings {
    bool distortion = true;
    bool tca = true;
    bool vignetting = true;
    double crop = 1.0;             // 这张图的裁切系数
    double manualVignette = 0.0;   // 没有镜头配置时的通用暗角校正强度 0..1
};

// 按 lensfun 的约定做校正:畸变 / 色差的半径以标定画幅短边的一半为 1(Hugin 坐标),
// 暗角以标定画幅对角线的一半为 1;暗角在线性光下乘回去。畸变校正后自动缩放到不露黑边。
// 输入 ARGB32 / RGBA64(其它格式先转 ARGB32),输出同格式;cancel 置位返回空图。
QImage correct(const QImage& source, const Profile& profile, const Settings& settings,
               const std::atomic_bool* cancel = nullptr);

// 畸变校正后不露黑边所需的放大倍数(>1 放大,<1 缩小)。没有畸变参数时为 1。
double autoScale(const Profile& profile, const Settings& settings, QSize size);

}  // namespace lens
