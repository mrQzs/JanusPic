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
//
// F18 HUD 片1:播放控制扩展(暂停/继续/seek/逐帧/变速/循环覆写)。四条
// 时间契约不动:变速只作用于源延时、钳制放最后;暂停/seek/逐帧不消耗
// 圈数(仅自然播放越过末帧才递减);单发单帧结构不变(手动步进前必先
// 停表,严禁与排程并行双推进)。isActive() 分不清 暂停/播满/单帧闲置,
// 新代码一律用 state() 三态真值。Q_PROPERTY/Q_INVOKABLE 供 E2E 经
// findChild("apngPlayer") 跨 DLL 读写(类型不出 DLL)。
class FrameSequencePlayer : public QObject {
    Q_OBJECT
    Q_PROPERTY(int frameIndex READ frameIndex NOTIFY frameIndexChanged)
    Q_PROPERTY(int frameCount READ frameCount CONSTANT)
    Q_PROPERTY(int speedPercent READ speedPercent)
    Q_PROPERTY(int playState READ playStateInt)
public:
    static constexpr int kMinFrameDelayMs = 20;
    static constexpr int kMinSpeedPercent = 25;
    static constexpr int kMaxSpeedPercent = 400;

    // 三态真值:Idle=未启动/stop/空或单帧闲置;Playing=排程中;Paused=
    // 暂停(帧位保留);Finished=有限循环播满自停(停在末帧)。
    enum class State { Idle, Playing, Paused, Finished };
    // 循环覆写(playbar 循环钮):Source=按源 loopCount(缺省,契约不变);
    // ForceInfinite=无限;ForceOnce=本圈播完即停。
    enum class LoopMode { Source, ForceInfinite, ForceOnce };

    explicit FrameSequencePlayer(janus::core::ApngResult seq,
                                 QObject* parent = nullptr);

    void start();                 // 立即发首帧并按其延时排程;空序列 no-op
    void stop();                  // 幂等;停止后不再发射(→Idle,帧位保留)
    bool isActive() const { return m_timer.isActive(); }

    State state() const { return m_state; }
    int   playStateInt() const { return int(m_state); }
    int   frameIndex() const { return m_index; }
    int   frameCount() const { return int(m_seq.frames.size()); }
    int   speedPercent() const { return m_speedPercent; }
    LoopMode loopMode() const { return m_loopMode; }
    int   loopCountSource() const { return m_seq.loopCount; }
    // 信息卡时长/帧率估算与帧导出(只读;越界返回空图)。
    int    totalDurationMs() const;
    int    currentDelayMs() const;   // 当前帧名义延时(钳最小值;越界 -1)
    int    elapsedUpToCurrentMs() const;   // 已播时长(变帧率精确累加)
    QImage frameImage(int index) const;

    Q_INVOKABLE void pause();       // Playing→Paused;其余态 no-op
    Q_INVOKABLE void resume();      // Paused→继续(全额延时重排);Finished→重播
    Q_INVOKABLE void togglePlay();  // Playing→pause;否则 resume/start
    // 夹界;发目标帧恰一次;不消耗圈数;Playing 按新帧延时重排;
    // 非 Playing(多帧)落 Paused。
    Q_INVOKABLE void seek(int frameIndex);
    Q_INVOKABLE void stepForward();   // 先暂停;推进一帧(末帧回卷首帧)
    Q_INVOKABLE void stepBackward();  // 先暂停;回退一帧(首帧回卷末帧)
    Q_INVOKABLE void setSpeedPercent(int percent);   // 夹 25-400;下一跳生效
    void setLoopMode(LoopMode m);

signals:
    void frameChanged(const QImage& frame);
    void frameIndexChanged(int index);   // 与 frameChanged 同拍(playbar 同步)
    void stateChanged();                 // 三态变化(无参,跨 DLL 友好)

private:
    void advance();               // 单帧推进(timer 单发,推进后再排程)
    void schedule();              // 按当前帧生效延时(变速后钳最小值)排下一跳
    void emitFrame();             // frameChanged + frameIndexChanged 同拍
    void setState(State s);       // 变化才发 stateChanged
    quint32 effectiveLoopCount() const;   // 按 LoopMode 折算(0=无限)

    janus::core::ApngResult m_seq;
    QTimer  m_timer;
    int     m_index = 0;
    quint32 m_remainingLoops = 0;   // 有限循环的剩余圈数;无限时不使用
    quint32 m_savedLoopsBeforeOnce = 0;   // ForceOnce 前的余量留档(可恢复)
    State    m_state = State::Idle;
    LoopMode m_loopMode = LoopMode::Source;
    int      m_speedPercent = 100;
};

}  // namespace janus::ui
