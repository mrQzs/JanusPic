#pragma once

#include "janus/core/VideoThumbnailer.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QString>
#include <QThreadPool>

#include <atomic>

class QTimer;

namespace janus::ui {

// F27 片3:进程级视频缩略图队列(设计 §2-T5)。
//
// 浏览窗为网格/详情各建一个 ThumbnailLoader(clearPending 语义有意隔离),
// 视频若各建即并发 ×2、同路径跨实例重复烧 Shell——本类以**进程级惰性单例
// (挂 qApp)**统一:path 单键在飞去重(提取尺寸全局固定 256,消费方降采
// 样,尺寸不进键)、源代际 invalidate(仅源切换推进,视图切换不清)、失败
// 分类(终态负缓存 / 暂态 60s 冷却 + 单定时器到期广播 retryEligible)。
//
// 前提契约(二审中1):进程最多一个 FileBrowserWindow(main.cpp 懒建单
// 实例;F14 驻留销毁重建为串行)——代际推进者唯一;多窗需求出现时引
// client token(后续)。
//
// 生命周期(一审 M4/二审中4):Shell 同步调用不可取消——浏览窗析构零
// 等待(不触本单例);qApp 退出析构时清排队任务并等待至多两个已在执行
// 的调用结束(池并发 2)。
class VideoThumbQueue final : public QObject {
    Q_OBJECT
public:
    static constexpr int kFixedExtractEdge = 256;

    static VideoThumbQueue* instance();   // 惰性单例,parent = qApp

    void request(const QString& path);    // GUI 线程;去重/负缓存/冷却内判
    void invalidate();                    // 源切换:代际++/清冷却负缓存在飞
    void setCooldownForTest(int ms);
    int  inFlightCountForTest() const { return m_inFlight.size(); }

signals:
    void thumbReady(const QString& path, const QImage& thumb);
    void videoMetaReady(const QString& path, const janus::core::VideoMeta& meta);
    void thumbFailed(const QString& path, bool permanent);
    void retryEligible(const QString& path);   // 冷却到期(二审中3)

private:
    explicit VideoThumbQueue(QObject* parent);
    ~VideoThumbQueue() override;   // qApp 退出:clear + waitForDone(≤2 在飞)
    void scheduleRetryTimer();     // 单定时器指向最近到期时刻

    QThreadPool           m_pool;
    QSet<QString>         m_inFlight;      // 仅 GUI 线程
    QSet<QString>         m_permanent;     // 终态负缓存
    QHash<QString, qint64> m_failedUntil;  // 暂态冷却(绝对 ms 时刻)
    std::atomic<quint64>  m_generation{0};
    QTimer*               m_retryTimer = nullptr;
    int                   m_cooldownMs = 60000;
};

}  // namespace janus::ui
