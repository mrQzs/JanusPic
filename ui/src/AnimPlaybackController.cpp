#include "AnimPlaybackController.h"

#include "FrameSequencePlayer.h"

#include <QCoreApplication>
#include <QFutureWatcher>
#include <QImageReader>
#include <QMovie>
#include <QPointer>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <memory>

namespace janus::ui {
namespace {
struct FrameCountPoolState {
    QPointer<QCoreApplication> application;
    QPointer<QThreadPool> pool;
    bool stopping = false;
};
FrameCountPoolState& frameCountPoolState() {
    static FrameCountPoolState state;
    return state;
}
void destroyFrameCountPool() {
    auto& state = frameCountPoolState();
    state.stopping = true;
    // Qt post routines run while Qt and image plugins are still available,
    // before Windows DLL detach can terminate idle worker threads underneath us.
    auto* pool = state.pool.data();
    state.pool.clear();
    delete pool; // QThreadPool drains outstanding tasks and joins its threads.
}
QThreadPool* frameCountPool() {
    auto* app = QCoreApplication::instance();
    if (!app || QCoreApplication::closingDown() || QThread::currentThread() != app->thread()) return nullptr;
    auto& state = frameCountPoolState();
    if (state.application != app) {
        state.application = app;
        state.stopping = false;
    }
    if (state.stopping) return nullptr;
    if (!state.pool) {
        auto* pool = new QThreadPool(app);
        pool->setMaxThreadCount(1);
        state.pool = pool;
        qAddPostRoutine(destroyFrameCountPool);
        QObject::connect(app, &QCoreApplication::aboutToQuit, pool, [] {
            auto& current = frameCountPoolState();
            current.stopping = true;
            if (current.pool) current.pool->waitForDone();
        });
    }
    return state.pool;
}
} // namespace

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

int FrameSequenceAdapter::elapsedMs() const {
    return m_p->elapsedUpToCurrentMs();
}

int FrameSequenceAdapter::currentDelayMs() const {
    // 复核修正(低1):取**当前帧**名义延时(播放端同口径钳最小值)——
    // 变帧率动画/seek 后 HUD 帧率读数才准。
    return m_p->currentDelayMs();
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

QMovieAdapter::~QMovieAdapter() {
    if (m_countAlive) m_countAlive->store(false);   // 排队任务早退
}

QMovieAdapter::QMovieAdapter(QMovie* movie)
    : AnimPlaybackController(movie), m_m(movie) {
    // 复核修正(高1):帧数后台计数——QMovie::frameCount 对 GIF 是 GUI
    // 线程全文件扫描;QImageReader 在 worker 独立读同一文件,就绪后经
    // queued 回本线程记账并请 UI 重取;应用退出前回收计数池,不延至 DLL 卸载。
    const QString path = m_m->fileName();
    if (auto* countPool = path.isEmpty() ? nullptr : frameCountPool()) {
        // 联审修正:①应用生命周期内的串行池(快速换图时扫描不并发堆积);
        // ②任务不可取消,用存活令牌在开扫前早退——排队陈旧任务
        // 零成本放弃;③就绪后补:帧数已知才可能的末帧拦停、
        // 解码像素预算复核(压缩体积小≠解码内存小,联审高1)。
        auto aliveToken = std::make_shared<std::atomic<bool>>(true);
        m_countAlive = aliveToken;
        auto* watcher = new QFutureWatcher<int>(this);
        connect(watcher, &QFutureWatcherBase::finished, this,
                [this, watcher]() {
                    m_cachedCount = qMax(0, watcher->future().takeResult());
                    watcher->deleteLater();
                    QPointer<QMovieAdapter> alive(this);   // 终轮高1
                    if (!m_loopEnabled && m_cachedCount > 0
                        && m_m->state() == QMovie::Running
                        && m_m->currentFrameNumber() == m_cachedCount - 1) {
                        m_forcedFinished = true;   // 就绪前关循环且已在末帧
                        m_m->setPaused(true);      // 直连槽可销毁本体
                        if (!alive) return;
                    }
                    const QImage cur = m_m->currentImage();
                    if (m_m->cacheMode() == QMovie::CacheAll
                        && m_cachedCount > 0 && !cur.isNull()) {
                        const qint64 est = qint64(cur.width()) * cur.height()
                                           * 4 * m_cachedCount;
                        if (est > 512ll * 1024 * 1024)
                            m_m->setCacheMode(QMovie::CacheNone);
                    }
                    emit playStateChanged();   // 帧数就绪:playbar 重同步
                });
        watcher->setFuture(QtConcurrent::run(countPool,
                                             [path, aliveToken]() {
            if (!aliveToken->load()) return 0;   // 陈旧任务:开扫前早退
            return QImageReader(path).imageCount();
        }));
    }
    connect(m_m, &QMovie::frameChanged, this, [this](int frame) {
        // 关循环=单次:末帧拦停(QMovie 对无限循环源不发 finished,无
        // 强制单次 API)。复核修正(中3/中4):先置 Finished 再暂停,
        // stateChanged 的直连槽看到的即终态;seek 引发的换帧不拦
        //(自然推进才算播满)。
        if (!m_loopEnabled && !m_seekGuard && m_cachedCount > 0
            && frame == m_cachedCount - 1
            && m_m->state() == QMovie::Running) {
            m_forcedFinished = true;
            QPointer<QMovieAdapter> alive(this);
            m_m->setPaused(true);   // → stateChanged(直连槽可销毁本体)
            if (!alive) return;     // 联审高2
            emit frameIndexChanged(frame);
            return;
        }
        emit frameIndexChanged(frame);
    });
    connect(m_m, &QMovie::stateChanged, this,
            [this](QMovie::MovieState) { emit playStateChanged(); });
    // 有限循环源播满:开循环 = 自动重播(统一接口「开=无限」对有限源也
    // 成立,复核修正中6);关循环 = 自然停,Finished 由 state() 映射。
    connect(m_m, &QMovie::finished, this, [this]() {
        if (m_loopEnabled) {
            m_m->start();
            return;
        }
        emit playStateChanged();
    });
}

AnimPlaybackController::State QMovieAdapter::state() const {
    if (m_forcedFinished) return State::Finished;
    switch (m_m->state()) {
        case QMovie::Running:    return State::Playing;
        case QMovie::Paused:     return State::Paused;
        case QMovie::NotRunning: break;
    }
    // 起播前/播满后都是 NotRunning:停在末帧视为播满,否则闲置。
    const int n = m_cachedCount;
    return (n > 0 && m_m->currentFrameNumber() == n - 1) ? State::Finished
                                                         : State::Idle;
}

int QMovieAdapter::frameIndex() const { return m_m->currentFrameNumber(); }
// 复核修正(高1):只报后台缓存值,绝不触发 QMovie::frameCount 的
// GUI 线程全扫;0=未知(playbar 退化帧号显示、禁 scrub)。
int QMovieAdapter::frameCount() const { return m_cachedCount; }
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
    const int n = m_cachedCount;
    if (n > 0) frame = qBound(0, frame, n - 1);
    if (frame < 0) return;
    if (frame < m_m->currentFrameNumber() && !canSeekBackward()) return;
    m_forcedFinished = false;
    m_seekGuard = true;   // 复核修正(中4):seek 落在末帧不算「播满」
    QPointer<QMovieAdapter> alive(this);
    m_m->jumpToFrame(frame);   // 同步发帧,直连槽可销毁本体(联审高2)
    if (!alive) return;
    m_seekGuard = false;
}

void QMovieAdapter::stepForward() {
    pause();
    m_forcedFinished = false;
    const int n = m_cachedCount;
    m_seekGuard = true;
    QPointer<QMovieAdapter> alive(this);
    if (n > 0)
        m_m->jumpToFrame((m_m->currentFrameNumber() + 1) % n);   // 末帧回卷
    else
        m_m->jumpToNextFrame();   // 帧数未知:只前进
    if (!alive) return;
    m_seekGuard = false;
}

void QMovieAdapter::stepBackward() {
    pause();
    const int n = m_cachedCount;
    if (n <= 0 || !canSeekBackward()) return;   // 未知帧数/不可倒退:no-op
    m_forcedFinished = false;
    m_seekGuard = true;
    QPointer<QMovieAdapter> alive(this);
    m_m->jumpToFrame((m_m->currentFrameNumber() + n - 1) % n);
    if (!alive) return;
    m_seekGuard = false;
}

void QMovieAdapter::setSpeedPercent(int percent) {
    // QMovie 自有节拍(无 20ms 契约,那是 APNG 通道的);夹同一档域。
    m_m->setSpeed(qBound(25, percent, 400));
}

void QMovieAdapter::setLoopEnabled(bool on) {
    m_loopEnabled = on;
    if (on && m_forcedFinished) m_forcedFinished = false;
    // 复核修正(中7):正显示末帧时关循环,唯一的 frameChanged 拦截点已
    // 错过——就地拦停,免得多播整整一圈。
    if (!on && m_cachedCount > 0 && m_m->state() == QMovie::Running
        && m_m->currentFrameNumber() == m_cachedCount - 1) {
        m_forcedFinished = true;
        m_m->setPaused(true);
    }
}

}  // namespace janus::ui
