#pragma once

#include <QObject>
#include <QSet>
#include <QString>
#include <QThreadPool>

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

private:
    janus::core::IImageSourceRegistry* m_registry = nullptr;
    QThreadPool                        m_pool;
    QSet<QString>                      m_inFlight;   // 仅 GUI 线程访问
};

}  // namespace janus::ui
