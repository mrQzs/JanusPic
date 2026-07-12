#pragma once

#include <QString>

namespace janus::ui {

// F18 片1:动画探测——kDocumentOpened 后判定该路径是否改走 QMovie 动画
// 通道(自 MainWindow::onDocumentEvent 抽出成可测自由函数)。
// 片3 将扩展 ApngBacked(自研组帧器通道)。
enum class AnimProbe { None, QMovieBacked };

AnimProbe probeAnimation(const QString& path);

// 测试注入:GIF 结构行走的字节预算(超预算按静态取舍,设计 §3.2)。
// 传 <=0 恢复默认 32MB。先例 WicImageSource::setMaxPixelsForTest。
void setGifProbeBudgetForTest(qint64 bytes);

}  // namespace janus::ui
