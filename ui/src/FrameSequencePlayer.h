#pragma once

#include "janus/core/ApngDecoder.h"

#include <QImage>
#include <QObject>
#include <QTimer>

namespace janus::ui {

// F18 片3a:帧序列播放器(APNG 通道的 QMovie 等价物)。时间契约(设计
// §4,一审高3):帧间隔 = max(源延时, kMinFrameDelayMs)——0 延时合法但
// 不得饿死事件循环;单次 timeout 只推进一帧;loopCount=0 无限循环,非 0
// 播满即自停并停在末帧。生命周期随 parent(挂 ImageView,片3b),析构
// 自停,无悬挂回调。
class FrameSequencePlayer : public QObject {
    Q_OBJECT
public:
    static constexpr int kMinFrameDelayMs = 20;

    explicit FrameSequencePlayer(janus::core::ApngResult seq,
                                 QObject* parent = nullptr);

    void start();                 // 立即发首帧并按其延时排程;空序列 no-op
    void stop();                  // 幂等;停止后不再发射
    bool isActive() const { return m_timer.isActive(); }

signals:
    void frameChanged(const QImage& frame);

private:
    void advance();               // 单帧推进(timer 单发,推进后再排程)
    void schedule();              // 按当前帧延时(钳最小值)排下一跳

    janus::core::ApngResult m_seq;
    QTimer  m_timer;
    int     m_index = 0;
    quint32 m_remainingLoops = 0;   // 有限循环的剩余圈数;无限时不使用
};

}  // namespace janus::ui
