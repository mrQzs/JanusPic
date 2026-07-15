#pragma once

#include <QObject>
#include <QSet>
#include <QString>
#include <QThreadPool>

#include <atomic>

class QImage;

namespace janus::core { class IImageSourceRegistry; }

namespace janus::ui {

// 后台缩略图解码器：复用内核图像源注册表，在线程池里解码 + 降采样，
// 经队列连接把结果发回 GUI 线程。在飞请求去重。
class ThumbnailLoader : public QObject {
    Q_OBJECT
public:
    explicit ThumbnailLoader(janus::core::IImageSourceRegistry* registry,
                             QObject* parent = nullptr);
    ~ThumbnailLoader() override;

    void request(const QString& path, int edgePx);   // GUI 线程调用
    void clearPending();                              // 清空在飞登记（换目录）

signals:
    void ready(const QString& path, const QImage& thumb);
    // 解码失败(open 失败 / readFrame 空):让模型清在飞登记并有限重试,否则
    // 瞬时失败(文件被锁/网络抖动/OOM)的格子会永久空白不再请求。
    void failed(const QString& path);

private:
    janus::core::IImageSourceRegistry* m_registry = nullptr;
    QThreadPool                        m_pool;
    QSet<QString>                      m_inFlight;   // 仅 GUI 线程访问
    // R1/T4.4:代际守卫——clearPending 只能丢排队任务,在跑任务完成后的
    // 回投须按提交时代际丢弃,否则旧目录缩略图回投到新目录网格。
    std::atomic<quint64>               m_generation{0};
};

}  // namespace janus::ui
