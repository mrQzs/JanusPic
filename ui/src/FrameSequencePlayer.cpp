#include "FrameSequencePlayer.h"

namespace janus::ui {

FrameSequencePlayer::FrameSequencePlayer(janus::core::ApngResult seq,
                                         QObject* parent)
    : QObject(parent), m_seq(std::move(seq)) {
    m_timer.setSingleShot(true);   // 单发再排程 = 单次 timeout 恒一帧
    connect(&m_timer, &QTimer::timeout, this, &FrameSequencePlayer::advance);
}

void FrameSequencePlayer::start() {
    if (!m_seq.valid()) return;
    m_index = 0;
    // loopCount 语义(APNG num_plays):播放整个序列的次数;0=无限。
    // 播放端按剩余圈数递减(二审中3:不做可溢出的累计计数)。
    m_remainingLoops = quint32(m_seq.loopCount);
    emit frameChanged(m_seq.frames[0].image);
    if (m_seq.frames.size() == 1) return;   // 单帧即静态:不排程空转
    schedule();
}

void FrameSequencePlayer::stop() { m_timer.stop(); }

void FrameSequencePlayer::schedule() {
    m_timer.start(qMax(m_seq.frames[m_index].delayMs, kMinFrameDelayMs));
}

void FrameSequencePlayer::advance() {
    if (m_index + 1 >= m_seq.frames.size()) {          // 一圈播完
        if (m_seq.loopCount != 0 && --m_remainingLoops == 0)
            return;                                    // 播满自停,停在末帧
        m_index = 0;
    } else {
        ++m_index;
    }
    emit frameChanged(m_seq.frames[m_index].image);
    schedule();
}

}  // namespace janus::ui
