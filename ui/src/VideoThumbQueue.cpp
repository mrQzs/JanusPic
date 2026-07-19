#include "VideoThumbQueue.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QMetaObject>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <limits>

namespace janus::ui {

using janus::core::VideoThumbnail;
using janus::core::VideoThumbnailer;

VideoThumbQueue* VideoThumbQueue::instance() {
    // 惰性单例挂 qApp:浏览窗析构不触及(设计 T5 生命周期契约)。
    static QPointer<VideoThumbQueue> s_instance;
    if (!s_instance)
        s_instance = new VideoThumbQueue(QCoreApplication::instance());
    return s_instance;
}

VideoThumbQueue::VideoThumbQueue(QObject* parent) : QObject(parent) {
    qRegisterMetaType<janus::core::VideoMeta>();   // queued 信号载荷
    m_pool.setMaxThreadCount(2);   // 防系统解码器并发过载(设计 T5)
    m_retryTimer = new QTimer(this);
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, [this]() {
        // 到期扫描:清出已过冷却者并广播(可见视图重新 request,二审中3)。
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QStringList due;
        for (auto it = m_failedUntil.begin(); it != m_failedUntil.end();) {
            if (it.value() <= now) {
                due << it.key();
                it = m_failedUntil.erase(it);
            } else {
                ++it;
            }
        }
        for (const QString& p : due) emit retryEligible(p);
        scheduleRetryTimer();
    });
}

VideoThumbQueue::~VideoThumbQueue() {
    // qApp 退出:清排队任务,等待至多两个已在执行的 Shell 调用(二审中4;
    // 卡死处理器为极端残余风险,成文)。
    m_pool.clear();
    m_pool.waitForDone();
}

void VideoThumbQueue::setCooldownForTest(int ms) {
    m_cooldownMs = qMax(1, ms);
}

void VideoThumbQueue::invalidate() {
    ++m_generation;
    // 片2-4复核中1:排队未启动的旧源任务一并丢弃——否则慢处理器/网络盘
    // 场景切目录后,新源请求排在旧源长队之后延迟数十秒(正在执行的至多
    // 2 个无法取消,由代际守卫丢其回投)。
    m_pool.clear();
    m_inFlight.clear();      // 旧回投按代际丢弃,登记即刻可重请求
    m_permanent.clear();
    m_failedUntil.clear();
    if (m_retryTimer) m_retryTimer->stop();
}

void VideoThumbQueue::scheduleRetryTimer() {
    if (m_failedUntil.isEmpty()) return;
    qint64 nearest = std::numeric_limits<qint64>::max();
    for (auto it = m_failedUntil.cbegin(); it != m_failedUntil.cend(); ++it)
        nearest = qMin(nearest, it.value());
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_retryTimer->start(
        int(std::clamp<qint64>(nearest - now, 1, 3600000)));
}

void VideoThumbQueue::request(const QString& path) {
    if (m_permanent.contains(path)) return;                     // 终态负缓存
    const auto cool = m_failedUntil.constFind(path);
    if (cool != m_failedUntil.cend()
        && cool.value() > QDateTime::currentMSecsSinceEpoch())
        return;                                                 // 冷却期内
    if (m_inFlight.contains(path)) return;                      // 在飞去重
    m_inFlight.insert(path);
    const quint64 gen = m_generation.load();
    QPointer<VideoThumbQueue> self(this);
    m_pool.start([self, path, gen]() {
        const VideoThumbnail result =
            VideoThumbnailer::extract(path, kFixedExtractEdge);
        QMetaObject::invokeMethod(
            self, [self, path, gen, result]() {
                if (!self) return;
                if (gen != self->m_generation.load()) return;   // 源已切换
                self->m_inFlight.remove(path);
                if (result.thumbnailOk) {
                    emit self->thumbReady(path, result.frame);
                } else if (VideoThumbnailer::isPermanentFailure(result.hresult)
                           || result.staExhausted) {   // 片1复核中2:重试用尽
                                                        // =终态,不进冷却循环
                    self->m_permanent.insert(path);
                    emit self->thumbFailed(path, true);
                } else {
                    self->m_failedUntil.insert(
                        path, QDateTime::currentMSecsSinceEpoch()
                                  + self->m_cooldownMs);
                    self->scheduleRetryTimer();
                    emit self->thumbFailed(path, false);
                }
                if (result.meta.valid)
                    emit self->videoMetaReady(path, result.meta);
            },
            Qt::QueuedConnection);
    });
}

}  // namespace janus::ui
