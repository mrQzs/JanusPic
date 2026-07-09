#include "janus/base/ThreadPoolTuning.h"

#include <QDebug>
#include <QThread>
#include <QThreadPool>

namespace janus::base {

void capGlobalThreadPool() {
    const int cap = qMax(2, QThread::idealThreadCount() - 1);
    QThreadPool::globalInstance()->setMaxThreadCount(cap);
    // 启动期可观测性(设计 R1 T3.3 验收项):上限是否生效一眼可查。
    qInfo().noquote() << QStringLiteral("janus.base: global thread pool capped at %1 (ideal=%2)")
                             .arg(cap)
                             .arg(QThread::idealThreadCount());
}

}  // namespace janus::base
