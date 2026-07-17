#include "FrameSequencePlayer.h"

#include <QPointer>

#include <algorithm>
#include <climits>

namespace janus::ui {

FrameSequencePlayer::FrameSequencePlayer(janus::core::ApngResult seq,
                                         QObject* parent)
    : QObject(parent), m_seq(std::move(seq)) {
    m_timer.setSingleShot(true);   // 单发再排程 = 单次 timeout 恒一帧
    connect(&m_timer, &QTimer::timeout, this, &FrameSequencePlayer::advance);
}

quint32 FrameSequencePlayer::effectiveLoopCount() const {
    switch (m_loopMode) {
        case LoopMode::ForceInfinite: return 0;
        case LoopMode::ForceOnce:     return 1;
        case LoopMode::Source:        break;
    }
    return quint32(m_seq.loopCount);
}

void FrameSequencePlayer::start() {
    if (!m_seq.valid()) return;
    m_index = 0;
    // loopCount 语义(APNG num_plays):播放整个序列的次数;0=无限。
    // 播放端按剩余圈数递减(二审中3:不做可溢出的累计计数)。
    m_remainingLoops = effectiveLoopCount();
    if (m_seq.frames.size() == 1) {         // 单帧即静态:不排程空转
        emitFrame();
        setState(State::Idle);
        return;
    }
    // 片1 复核修正(高3):先置态再发首帧——同步直连槽在首帧里调 pause()
    // 时状态须已是 Playing,否则暂停请求被随后的置态覆盖丢失;发完再按
    // 「态仍为 Playing」才排程(槽内已暂停/停止则不再排)。联审(高2):
    // 直连槽可换图销毁本体,发完必须验活再触碰成员。
    setState(State::Playing);
    QPointer<FrameSequencePlayer> alive(this);
    emitFrame();                            // 同步发首帧恰一次(时序契约)
    if (!alive) return;
    if (m_state == State::Playing) schedule();
}

void FrameSequencePlayer::stop() {
    m_timer.stop();
    setState(State::Idle);   // 帧位保留(原语义:stop 不重置 m_index)
}

void FrameSequencePlayer::pause() {
    if (m_state != State::Playing) return;
    m_timer.stop();
    setState(State::Paused);
}

void FrameSequencePlayer::resume() {
    if (m_state == State::Paused) {
        // 全额延时重排(契约不要求相位精确;剩余延时语义留待需要时再加)。
        schedule();
        setState(State::Playing);
        return;
    }
    if (m_state == State::Finished) start();   // 播满后继续 = 重播
}

void FrameSequencePlayer::togglePlay() {
    if (m_state == State::Playing) {
        pause();
        return;
    }
    if (m_state == State::Paused || m_state == State::Finished) {
        resume();
        return;
    }
    if (m_seq.valid() && m_seq.frames.size() > 1) start();   // Idle 多帧
}

void FrameSequencePlayer::seek(int frameIndex) {
    if (!m_seq.valid()) return;
    m_index = std::clamp(frameIndex, 0, int(m_seq.frames.size()) - 1);
    QPointer<FrameSequencePlayer> alive(this);
    emitFrame();   // 发目标帧恰一次;不消耗圈数(seek 不动 m_remainingLoops)
    if (!alive) return;   // 联审高2:直连槽可销毁本体
    if (m_seq.frames.size() == 1) return;   // 单帧:保持 Idle
    if (m_state == State::Playing) {
        schedule();   // 按目标帧延时重排(单发结构,无补帧突发)
        return;
    }
    setState(State::Paused);   // Idle/Paused/Finished 落 Paused,可续播
}

void FrameSequencePlayer::stepForward() {
    if (!m_seq.valid() || m_seq.frames.size() <= 1) return;
    pause();   // 手动步进必先停表:严禁与排程并行双推进(单发单帧契约)
    m_index = (m_index + 1) % int(m_seq.frames.size());
    QPointer<FrameSequencePlayer> alive(this);
    emitFrame();
    if (!alive) return;
    setState(State::Paused);   // Finished/Idle 步进后也可续播
}

void FrameSequencePlayer::stepBackward() {
    if (!m_seq.valid() || m_seq.frames.size() <= 1) return;
    pause();
    m_index = (m_index + int(m_seq.frames.size()) - 1)
              % int(m_seq.frames.size());
    QPointer<FrameSequencePlayer> alive(this);
    emitFrame();
    if (!alive) return;
    setState(State::Paused);
}

void FrameSequencePlayer::setSpeedPercent(int percent) {
    m_speedPercent =
        std::clamp(percent, kMinSpeedPercent, kMaxSpeedPercent);
    // 播放中不打断在途单发(下一跳按新速生效),避免改速引发补帧突发。
}

void FrameSequencePlayer::setLoopMode(LoopMode m) {
    if (m_loopMode == m) return;
    m_loopMode = m;
    // 中途切换的圈数记账:ForceOnce=本圈播完即停;切回 Source **不重置**
    // ——ForceInfinite 期间不递减,m_remainingLoops 冻结着切走前已消耗后
    // 的余量,直接续用才是正确记账(片1 复核中2:重置会把已播圈数还魂)。
    // ForceInfinite 不用圈数。播满态(Finished)不复活,由 resume 重播。
    if (m_state == State::Playing || m_state == State::Paused) {
        if (m == LoopMode::ForceOnce) {
            m_savedLoopsBeforeOnce = m_remainingLoops;   // 联审:留档可恢复
            m_remainingLoops = 1;
        } else if (m == LoopMode::Source && m_savedLoopsBeforeOnce > 0) {
            // ForceOnce 破坏性改过余量,切回 Source 恢复留档(联审:有限源
            // 不得因来回切换提前 Finished)。
            m_remainingLoops = m_savedLoopsBeforeOnce;
            m_savedLoopsBeforeOnce = 0;
        }
    }
}

int FrameSequencePlayer::elapsedUpToCurrentMs() const {
    // 已播时长 = 当前帧之前各帧生效延时之和(联审:等时均摊对变帧率错)。
    qint64 total = 0;
    for (int i = 0; i < m_index && i < int(m_seq.frames.size()); ++i)
        total += qMax(m_seq.frames[i].delayMs, kMinFrameDelayMs);
    return int(qMin<qint64>(total, INT_MAX));
}

int FrameSequencePlayer::totalDurationMs() const {
    qint64 total = 0;
    for (const auto& f : m_seq.frames)
        total += qMax(f.delayMs, kMinFrameDelayMs);   // 与播放端同口径
    return int(qMin<qint64>(total, INT_MAX));
}

QImage FrameSequencePlayer::frameImage(int index) const {
    if (index < 0 || index >= int(m_seq.frames.size())) return {};
    return m_seq.frames[index].image;
}

void FrameSequencePlayer::emitFrame() {
    // 片1 复核修正(中1)+联审修正:frameChanged 的直连槽若嵌套 seek/step,
    // 新帧对已自发一对信号——外层若再补发旧帧号会与画面相反,只有帧号
    // 未被嵌套改动时才补发;槽销毁本体则直接撤退。
    const int idx = m_index;
    QPointer<FrameSequencePlayer> alive(this);
    emit frameChanged(m_seq.frames[idx].image);
    if (!alive) return;
    if (m_index == idx) emit frameIndexChanged(idx);
}

void FrameSequencePlayer::setState(State s) {
    if (m_state == s) return;
    m_state = s;
    emit stateChanged();
}

void FrameSequencePlayer::schedule() {
    // 变速作用于源延时、钳制放最后(时间契约:任何速度下实际间隔 ≥20ms,
    // 否则重现「0 延时饿死事件循环」);减速方向 qint64 中转防溢出。
    const qint64 scaled =
        qint64(m_seq.frames[m_index].delayMs) * 100 / m_speedPercent;
    m_timer.start(int(qMax<qint64>(scaled, kMinFrameDelayMs)));
}

void FrameSequencePlayer::advance() {
    if (m_index + 1 >= m_seq.frames.size()) {          // 一圈播完
        const quint32 lc = effectiveLoopCount();
        if (lc != 0 && (m_remainingLoops == 0 || --m_remainingLoops == 0)) {
            setState(State::Finished);                 // 播满自停,停在末帧
            return;
        }
        m_index = 0;
    } else {
        ++m_index;
    }
    QPointer<FrameSequencePlayer> alive(this);
    emitFrame();
    if (!alive) return;   // 联审高2:直连槽可销毁本体
    // 片1 复核修正(高3):发帧的直连槽可能已 pause()/stop()(停表并改
    // 态),此处无条件再排程会让暂停失效——只有仍在播放态才排下一跳。
    if (m_state == State::Playing) schedule();
}

int FrameSequencePlayer::currentDelayMs() const {
    // 片1 复核修正(低1):HUD 帧率取**当前帧**名义延时(播放端同口径钳
    // 最小值),变帧率动画/seek 后读数才准;均值口径留给 totalDurationMs。
    if (m_index < 0 || m_index >= int(m_seq.frames.size())) return -1;
    return qMax(m_seq.frames[m_index].delayMs, kMinFrameDelayMs);
}

}  // namespace janus::ui
