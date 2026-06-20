#include "SlideshowController.h"

#include <QTimer>

namespace janus::ui {

SlideshowController::SlideshowController(QObject* parent) : QObject(parent) {
    m_timer = new QTimer(this);
    m_timer->setInterval(m_intervalSec * 1000);
    connect(m_timer, &QTimer::timeout, this, &SlideshowController::advance);
}

void SlideshowController::start(const QStringList& paths, int startIndex) {
    m_paths = paths;
    if (m_paths.isEmpty()) { m_timer->stop(); return; }
    m_index = qBound(0, startIndex, count() - 1);
    emitCurrent();
    restartTimerIfPlaying();
}

void SlideshowController::stop() { m_timer->stop(); }

void SlideshowController::setPlaying(bool on) {
    m_playing = on;
    if (on) restartTimerIfPlaying(); else m_timer->stop();
    emit playingChanged(on);
}

void SlideshowController::togglePlay() { setPlaying(!m_playing); }

void SlideshowController::next() {
    if (count() == 0) return;
    m_index = (m_index + 1) % count();
    emitCurrent();
    restartTimerIfPlaying();
}

void SlideshowController::previous() {
    if (count() == 0) return;
    m_index = (m_index - 1 + count()) % count();
    emitCurrent();
    restartTimerIfPlaying();
}

void SlideshowController::setIntervalSec(int sec) {
    m_intervalSec = qBound(1, sec, 60);
    m_timer->setInterval(m_intervalSec * 1000);
}

void SlideshowController::setLoop(bool on) { m_loop = on; }

QString SlideshowController::currentPath() const {
    return (m_index >= 0 && m_index < count()) ? m_paths.at(m_index) : QString();
}

void SlideshowController::advance() {
    if (count() == 0) return;
    int ni = m_index + 1;
    if (ni >= count()) {
        if (m_loop) {
            ni = 0;
        } else {
            setPlaying(false);
            emit finished();
            return;   // 停在末张
        }
    }
    m_index = ni;
    emitCurrent();
    // 计时器为重复型，自动推进无需重启
}

void SlideshowController::emitCurrent() { emit indexChanged(m_index, currentPath()); }

void SlideshowController::restartTimerIfPlaying() {
    if (m_playing && count() > 1) m_timer->start();   // start() 重置间隔
    else m_timer->stop();
}

}  // namespace janus::ui
