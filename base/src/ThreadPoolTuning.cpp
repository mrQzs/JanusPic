#include "janus/base/ThreadPoolTuning.h"

#include <QDebug>
#include <QSemaphore>
#include <QThread>
#include <QThreadPool>

namespace janus::base {

namespace {

thread_local int g_heavyPermitDepth = 0;

QSemaphore& heavySemaphore() {
    static QSemaphore semaphore(heavyWorkLimit());
    return semaphore;
}

}  // namespace

void capGlobalThreadPool() {
    const int cap = qMax(2, QThread::idealThreadCount() - 1);
    QThreadPool::globalInstance()->setMaxThreadCount(cap);
    // 启动期可观测性(设计 R1 T3.3 验收项):上限是否生效一眼可查。
    qInfo().noquote() << QStringLiteral("janus.base: global thread pool capped at %1 (ideal=%2)")
                             .arg(cap)
                             .arg(QThread::idealThreadCount());
}

int heavyWorkLimit() noexcept {
    const int ideal = QThread::idealThreadCount();
    const int usable = ideal > 1 ? ideal - 1 : 1;
    return qBound(1, usable, 2);
}

int nestedWorkerLimit() noexcept {
    const int ideal = QThread::idealThreadCount();
    const int usable = ideal > 1 ? ideal - 1 : 1;
    // 两个重任务同时运行时仍为 UI 留出一核，且单个 codec/算法
    // 最多四个内部 worker，避免每帧再扩展成 16+线程。
    return qBound(1, usable / heavyWorkLimit(), 4);
}

bool currentThreadOwnsHeavyWorkPermit() noexcept {
    return g_heavyPermitDepth > 0;
}

HeavyWorkPermit::HeavyWorkPermit() {
    m_outermost = (g_heavyPermitDepth == 0);
    if (m_outermost) heavySemaphore().acquire();
    ++g_heavyPermitDepth;
}

HeavyWorkPermit::~HeavyWorkPermit() {
    if (g_heavyPermitDepth <= 0) return;   // 防御式保护；正常 RAII 不会命中
    --g_heavyPermitDepth;
    if (m_outermost) heavySemaphore().release();
}

}  // namespace janus::base
