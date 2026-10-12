#include "SlideshowController.h"

#include <QRandomGenerator>
#include <QTimer>

namespace janus::ui {

SlideshowController::SlideshowController(QObject* parent) : QObject(parent) {
    m_timer = new QTimer(this);
    m_timer->setInterval(m_intervalSec * 1000);
    connect(m_timer, &QTimer::timeout, this, &SlideshowController::advance);
}

void SlideshowController::start(const QStringList& paths, int startIndex) {
    m_finished = false;
    m_paths = paths;
    if (m_paths.isEmpty()) { m_timer->stop(); return; }
    m_index = qBound(0, startIndex, count() - 1);
    if (m_order == Order::Shuffle) rebuildShuffle(m_index);
    m_orderPos = (m_order == Order::Shuffle) ? 0 : m_index;
    emitCurrent();
    restartTimerIfPlaying();
}

void SlideshowController::stop() { m_timer->stop(); }

void SlideshowController::setPlaying(bool on) {
    m_playing = on;
    if (on && m_finished && count() > 0) {
        m_finished = false;
        m_orderPos = 0;
        // Replay the existing order, including its original shuffle. Pausing
        // or explicitly choosing another slide must not enter this path.
        m_index = m_order == Order::Shuffle && m_shuffle.size() == count()
            ? m_shuffle.first() : 0;
        emitCurrent();
    }
    if (on) restartTimerIfPlaying(); else m_timer->stop();
    emit playingChanged(on);
}

void SlideshowController::togglePlay() { setPlaying(!m_playing); }

void SlideshowController::setOrder(Order order) {
    if (m_order == order) return;
    m_order = order;
    if (count() == 0) return;
    if (order == Order::Shuffle) {
        rebuildShuffle(m_index);   // 当前张打头，其余洗牌
        m_orderPos = 0;
    } else {
        m_orderPos = m_index;      // 顺序：从当前真实索引继续
    }
}

int SlideshowController::playOrderPos() const { return m_orderPos; }

void SlideshowController::rebuildShuffle(int firstIndex) {
    m_shuffle.resize(count());
    for (int i = 0; i < count(); ++i) m_shuffle[i] = i;
    // Fisher–Yates；再把 firstIndex 交换到表首（当前张继续展示）。
    auto* rng = QRandomGenerator::global();
    for (int i = count() - 1; i > 0; --i)
        std::swap(m_shuffle[i], m_shuffle[int(rng->bounded(i + 1))]);
    const int at = int(m_shuffle.indexOf(firstIndex));
    if (at > 0) std::swap(m_shuffle[0], m_shuffle[at]);
}

int SlideshowController::stepInOrder(int delta) {
    const int n = count();
    if (m_order == Order::Shuffle && m_shuffle.size() == n) {
        m_orderPos = (m_orderPos + delta % n + n) % n;
        return m_shuffle[m_orderPos];
    }
    m_orderPos = (m_index + delta % n + n) % n;
    return m_orderPos;
}

void SlideshowController::next() {
    if (count() == 0) return;
    m_finished = false;
    m_index = stepInOrder(+1);
    emitCurrent();
    restartTimerIfPlaying();
}

void SlideshowController::previous() {
    if (count() == 0) return;
    m_finished = false;
    // 语义:回退"当前播放序"的上一段(乱序=洗牌表反向),与设计稿序列
    // 模型一致;不维护跨轮完整历史栈(重洗后仅表首保证是刚放张)。
    m_index = stepInOrder(-1);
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
    if (count() == 0 || m_finished) return;
    // 播放序末张 + 非循环：停下并宣告结束（顺序=最大索引，乱序=表尾）。
    const bool atOrderEnd = (m_order == Order::Shuffle)
        ? (m_orderPos + 1 >= count())
        : (m_index + 1 >= count());
    if (atOrderEnd && !m_loop) {
        m_finished = true;
        setPlaying(false);
        emit finished();
        return;   // 停在末张
    }
    if (atOrderEnd && m_order == Order::Shuffle) {
        rebuildShuffle(m_shuffle.isEmpty() ? 0 : m_shuffle.last());
        // 新一轮：表首是刚展示的末张，跳到第 2 项避免连续重复。
        m_orderPos = count() > 1 ? 1 : 0;
        m_index = m_shuffle[m_orderPos];
    } else {
        m_index = stepInOrder(+1);
    }
    emitCurrent();
    // 计时器为重复型，自动推进无需重启
}

void SlideshowController::emitCurrent() {
    m_slideClock.restart();
    emit indexChanged(m_index, currentPath());
}

void SlideshowController::restartTimerIfPlaying() {
    if (m_playing && count() > 1) m_timer->start();   // start() 重置间隔
    else m_timer->stop();
}

}  // namespace janus::ui
