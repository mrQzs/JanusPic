#pragma once

#include <QImage>
#include <QObject>

#include <atomic>
#include <memory>

class QMovie;

namespace janus::ui {

class FrameSequencePlayer;

// F18 HUD 片1:播放控制统一接口——QMovie(GIF/WebP)与
// FrameSequencePlayer(APNG)双通道的 playbar 抽象。只做控制与观察,
// **不拥有播放体**:适配器 parent 挂在播放体上,随 ImageView 的
// setMovie/setFrameSequence/stop* 生命周期同生共死;消费方(playbar)
// 不得缓存本指针跨换图,须靠 ImageView::animationChanged() 收敛重取。
class AnimPlaybackController : public QObject {
    Q_OBJECT
public:
    // 与 FrameSequencePlayer::State 同序(适配器直接映射)。
    enum class State { Idle, Playing, Paused, Finished };

    using QObject::QObject;

    virtual State  state() const = 0;
    virtual int    frameIndex() const = 0;
    virtual int    frameCount() const = 0;       // ≤0 = 未知(QMovie 部分格式)
    virtual int    speedPercent() const = 0;
    virtual bool   loopEnabled() const = 0;
    virtual bool   canSeekBackward() const = 0;
    virtual int    totalDurationMs() const = 0;  // ≤0 = 未知
    virtual int    elapsedMs() const = 0;        // 已播时长(≤0=未知;变帧率精确)
    virtual int    currentDelayMs() const = 0;   // 当前帧名义延时(HUD 帧率估算)
    virtual QImage currentFrameImage() const = 0;   // 导出当前帧(原始朝向)

    virtual void togglePlay() = 0;
    virtual void pause() = 0;
    virtual void resume() = 0;
    virtual void seek(int frame) = 0;
    virtual void stepForward() = 0;
    virtual void stepBackward() = 0;
    virtual void setSpeedPercent(int percent) = 0;
    virtual void setLoopEnabled(bool on) = 0;

signals:
    void frameIndexChanged(int index);
    void playStateChanged();
};

// APNG 通道适配器:薄转发 FrameSequencePlayer(时间契约全在播放体内,
// 适配器零时序逻辑)。parent = player。
class FrameSequenceAdapter final : public AnimPlaybackController {
    Q_OBJECT
public:
    explicit FrameSequenceAdapter(FrameSequencePlayer* player);

    State  state() const override;
    int    frameIndex() const override;
    int    frameCount() const override;
    int    speedPercent() const override;
    bool   loopEnabled() const override;
    bool   canSeekBackward() const override { return true; }   // 全帧内存,O(1)
    int    totalDurationMs() const override;
    int    elapsedMs() const override;
    int    currentDelayMs() const override;
    QImage currentFrameImage() const override;

    void togglePlay() override;
    void pause() override;
    void resume() override;
    void seek(int frame) override;
    void stepForward() override;
    void stepBackward() override;
    void setSpeedPercent(int percent) override;
    void setLoopEnabled(bool on) override;

private:
    FrameSequencePlayer* m_p;   // == parent(),寿命同源
};

// QMovie 通道适配器。向后 seek 依赖 CacheAll(ImageView::setMovie 按
// 文件体量预算开启;超预算不开,scrub/倒帧退化禁用——片1 复核高2:
// 无预算全缓存是 OOM 面)。帧数**后台线程**经 QImageReader 计数
//(片1 复核高1:QMovie::frameCount 对 GIF 是 GUI 线程全文件扫描,
// 会回归 F18 已消除的开图卡顿),就绪前 frameCount()≤0=未知,playbar
// 退化帧号显示。「关循环=单次」经末帧拦停实现(QMovie 无强制单次
// API:无限循环源的 finished 永不发);「开循环」对有限源 = finished
// 后自动重播。已知限制:播满(NotRunning)后 seek 再续播等价重播
//(QMovie 停止态无「从任意帧继续」能力,与 APNG 通道语义差异,接受)。
class QMovieAdapter final : public AnimPlaybackController {
    Q_OBJECT
public:
    explicit QMovieAdapter(QMovie* movie);
    ~QMovieAdapter() override;   // 息灭计数任务存活令牌(排队陈旧任务早退)

    State  state() const override;
    int    frameIndex() const override;
    int    frameCount() const override;
    int    speedPercent() const override;
    bool   loopEnabled() const override { return m_loopEnabled; }
    bool   canSeekBackward() const override;
    int    totalDurationMs() const override { return -1; }   // QMovie 不可知
    int    elapsedMs() const override { return -1; }          // 同上
    int    currentDelayMs() const override;
    QImage currentFrameImage() const override;

    void togglePlay() override;
    void pause() override;
    void resume() override;
    void seek(int frame) override;
    void stepForward() override;
    void stepBackward() override;
    void setSpeedPercent(int percent) override;
    void setLoopEnabled(bool on) override;

private:
    QMovie* m_m;                  // == parent(),寿命同源
    bool m_loopEnabled = true;    // 源格式多为无限循环,缺省视为开
    bool m_forcedFinished = false;   // 关循环后在末帧拦停的「播满」态
    bool m_seekGuard = false;     // seek 引发的 frameChanged 不做末帧拦停
    int  m_cachedCount = 0;       // 后台计数结果(0=未知,QImageReader)
    std::shared_ptr<std::atomic<bool>> m_countAlive;   // 计数任务存活令牌
};

}  // namespace janus::ui
