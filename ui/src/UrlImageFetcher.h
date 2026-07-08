#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

namespace janus::ui {

// F11(P42) 网络 URL 直接打开:把 http/https(测试用 file://)图片下载到系统
// 临时区,按内容(magic bytes)校验为可解码图像后发 fetched(本地路径),
// 交由现有打开流程接手。单请求语义(在飞忽略重复触发,防抖 + 旧结果覆盖);
// 校验/网络失败走 failed(调用方决定提示),不阻塞 UI。端点可为 file://
// (测试用本地图片模拟远端,先例 UpdateChecker)。
class UrlImageFetcher : public QObject {
    Q_OBJECT
public:
    explicit UrlImageFetcher(QObject* parent = nullptr);

    // 发起一次抓取;在飞期间的再次调用被忽略。url 需 http/https/file 且合法,
    // 否则同步 failed。
    void fetch(const QUrl& url);
    bool isBusy() const { return m_inFlight; }

    // 产物大小上限(字节)。超限判 failed,防超大/无穷响应吃满内存。setter
    // 主要作测试缝(小上限触发超限分支);<=0 忽略。
    void setMaxBytes(qint64 maxBytes);
    qint64 maxBytes() const { return m_maxBytes; }

    // http/https/file 且 URL 合法(非相对、有协议)——供 UI 判定「这段
    // 文本/链接可抓取」,与 fetch 的准入一致。
    static bool looksLikeSupportedUrl(const QUrl& url);

signals:
    void fetched(const QString& localPath);
    void failed(const QString& error);

private:
    void finish(QNetworkReply* reply);

    QNetworkAccessManager* m_nam = nullptr;
    bool m_inFlight = false;                    // 单请求守卫
    qint64 m_maxBytes = 64LL * 1024 * 1024;    // 64 MiB 默认上限
};

}  // namespace janus::ui
