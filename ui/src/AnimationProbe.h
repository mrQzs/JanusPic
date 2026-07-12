#pragma once

#include <QString>

namespace janus::ui {

// F18 片1/3c:动画探测——kDocumentOpened 后判定该路径走 QMovie 动画通道
// (gif/webp)、APNG 组帧器通道(png/apng 含 acTL)还是静态通道(自
// MainWindow::onDocumentEvent 抽出成可测自由函数)。
enum class AnimProbe { None, QMovieBacked, ApngBacked };

AnimProbe probeAnimation(const QString& path);

// 测试注入:GIF 结构行走的字节预算(超预算按静态取舍,设计 §3.2)。
// 传 <=0 恢复默认 32MB。先例 WicImageSource::setMaxPixelsForTest。
void setGifProbeBudgetForTest(qint64 bytes);

}  // namespace janus::ui
