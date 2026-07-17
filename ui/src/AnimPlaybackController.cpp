#include "AnimPlaybackController.h"

#include "FrameSequencePlayer.h"

#include <QMovie>

namespace janus::ui {

// ───────────────────────── FrameSequenceAdapter ─────────────────────────

FrameSequenceAdapter::FrameSequenceAdapter(FrameSequencePlayer* player)
    : AnimPlaybackController(player), m_p(player) {
    connect(m_p, &FrameSequencePlayer::frameIndexChanged, this,
            &AnimPlaybackController::frameIndexChanged);
    connect(m_p, &FrameSequencePlayer::stateChanged, this,
            &AnimPlaybackController::playStateChanged);
}

AnimPlaybackController::State FrameSequenceAdapter::state() const {
    return State(int(m_p->state()));   // 枚举同序,直接映射
}

int FrameSequenceAdapter::frameIndex() const { return m_p->frameIndex(); }
int FrameSequenceAdapter::frameCount() const { return m_p->frameCount(); }
int FrameSequenceAdapter::speedPercent() const { return m_p->speedPercent(); }

bool FrameSequenceAdapter::loopEnabled() const {
    switch (m_p->loopMode()) {
        case FrameSequencePlayer::LoopMode::ForceInfinite: return true;
        case FrameSequencePlayer::LoopMode::ForceOnce:     return false;
        case FrameSequencePlayer::LoopMode::Source:        break;
    }
    return m_p->loopCountSource() == 0;   // 源 0=无限 → 视为开
}

int FrameSequenceAdapter::totalDurationMs() const {
    return m_p->totalDurationMs();
}

int FrameSequenceAdapter::currentDelayMs() const {
    // 名义延时与播放端同口径(钳最小值),HUD 帧率估算用。
    const int total = m_p->totalDurationMs();
    const int n = m_p->frameCount();
    return n > 0 ? total / n : -1;
}

QImage FrameSequenceAdapter::currentFrameImage() const {
    return m_p->frameImage(m_p->frameIndex());
}

void FrameSequenceAdapter::togglePlay() { m_p->togglePlay(); }
void FrameSequenceAdapter::pause() { m_p->pause(); }
void FrameSequenceAdapter::resume() { m_p->resume(); }
void FrameSequenceAdapter::seek(int frame) { m_p->seek(frame); }
void FrameSequenceAdapter::stepForward() { m_p->stepForward(); }
void FrameSequenceAdapter::stepBackward() { m_p->stepBackward(); }
void FrameSequenceAdapter::setSpeedPercent(int percent) {
    m_p->setSpeedPercent(percent);
}
void FrameSequenceAdapter::setLoopEnabled(bool on) {
    m_p->setLoopMode(on ? FrameSequencePlayer::LoopMode::ForceInfinite
                        : FrameSequencePlayer::LoopMode::ForceOnce);
}

// ─────────────────────────── QMovieAdapter ───────────────────────────

QMovieAdapter::QMovieAdapter(QMovie* movie)
    : AnimPlaybackController(movie), m_m(movie) {
    connect(m_m, &QMovie::frameChanged, this, [this](int frame) {
        // 关循环=单次:末帧拦停(QMovie 对无限循环源不发 finished,无
        // 强制单次 API)。拦停即「播满」,停在末帧。
        if (!m_loopEnabled && m_m->frameCount() > 0
            && frame == m_m->frameCount() - 1
            && m_m->state() == QMovie::Running) {
            m_m->setPaused(true);
            m_forcedFinished = true;
            emit frameIndexChanged(frame);
            emit playStateChanged();
            return;
        }
        emit frameIndexChanged(frame);
    });
    connect(m_m, &QMovie::stateChanged, this,
            [this](QMovie::MovieState) { emit playStateChanged(); });
    // 有限循环源播满:QMovie 自然停(NotRunning)→ Finished 由 state() 映射。
    connect(m_m, &QMovie::finished, this,
            [this]() { emit playStateChanged(); });
}

AnimPlaybackController::State QMovieAdapter::state() const {
    if (m_forcedFinished) return State::Finished;
    switch (m_m->state()) {
        case QMovie::Running:    return State::Playing;
        case QMovie::Paused:     return State::Paused;
        case QMovie::NotRunning: break;
    }
    // 起播前/播满后都是 NotRunning:停在末帧视为播满,否则闲置。
    const int n = m_m->frameCount();
    return (n > 0 && m_m->currentFrameNumber() == n - 1) ? State::Finished
                                                         : State::Idle;
}

int QMovieAdapter::frameIndex() const { return m_m->currentFrameNumber(); }
int QMovieAdapter::frameCount() const { return m_m->frameCount(); }
int QMovieAdapter::speedPercent() const { return m_m->speed(); }

bool QMovieAdapter::canSeekBackward() const {
    return m_m->cacheMode() == QMovie::CacheAll;
}

int QMovieAdapter::currentDelayMs() const { return m_m->nextFrameDelay(); }

QImage QMovieAdapter::currentFrameImage() const {
    return m_m->currentImage();
}

void QMovieAdapter::togglePlay() {
    if (state() == State::Playing) {
        pause();
        return;
    }
    resume();
}

void QMovieAdapter::pause() {
    if (m_m->state() == QMovie::Running) m_m->setPaused(true);
}

void QMovieAdapter::resume() {
    if (m_forcedFinished || m_m->state() == QMovie::NotRunning) {
        // 播满后继续 = 重播(与 APNG 通道语义对齐)。
        m_forcedFinished = false;
        m_m->stop();
        m_m->start();
        return;
    }
    if (m_m->state() == QMovie::Paused) m_m->setPaused(false);
}

void QMovieAdapter::seek(int frame) {
    const int n = m_m->frameCount();
    if (n > 0) frame = qBound(0, frame, n - 1);
    if (frame < 0) return;
    if (frame < m_m->currentFrameNumber() && !canSeekBackward()) return;
    m_forcedFinished = false;
    m_m->jumpToFrame(frame);
}

void QMovieAdapter::stepForward() {
    pause();
    m_forcedFinished = false;
    const int n = m_m->frameCount();
    if (n > 0) {
        m_m->jumpToFrame((m_m->currentFrameNumber() + 1) % n);   // 末帧回卷
        return;
    }
    m_m->jumpToNextFrame();   // 帧数未知:只前进
}

void QMovieAdapter::stepBackward() {
    pause();
    const int n = m_m->frameCount();
    if (n <= 0 || !canSeekBackward()) return;   // 未知帧数/不可倒退:no-op
    m_forcedFinished = false;
    m_m->jumpToFrame((m_m->currentFrameNumber() + n - 1) % n);
}

void QMovieAdapter::setSpeedPercent(int percent) {
    // QMovie 自有节拍(无 20ms 契约,那是 APNG 通道的);夹同一档域。
    m_m->setSpeed(qBound(25, percent, 400));
}

void QMovieAdapter::setLoopEnabled(bool on) {
    m_loopEnabled = on;
    if (on && m_forcedFinished) m_forcedFinished = false;
}

}  // namespace janus::ui
