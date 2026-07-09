#include "janus/base/ThreadPoolTuning.h"

#include <QThread>
#include <QThreadPool>

namespace janus::base {

void capGlobalThreadPool() {
    QThreadPool::globalInstance()->setMaxThreadCount(
        qMax(2, QThread::idealThreadCount() - 1));
}

}  // namespace janus::base
