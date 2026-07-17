#pragma once

#include <QObject>
#include <QPointer>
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

    // F11 片2(additive):取消在飞抓取——中止后仍走 failed(归因「已取消」),
    // 既有信号语义不变;空闲时调用为 no-op。
    void cancel();

    // F11 片3(additive):失败分型(设计 三错误分型 + 取消降噪)。
    // Network=连接/超时/中止/超限等;NotImage=内容不是可识别图片;
    // Unsupported=内容像已知图片格式但本机解码器未启(按 URL 后缀提示);
    // Cancelled=用户主动取消(UI 静默回输入态)。
    enum class FailKind { Network = 0, NotImage = 1, Unsupported = 2,
                          Cancelled = 3 };

    // 产物大小上限(字节)。超限判 failed,防超大/无穷响应吃满内存。setter
    // 主要作测试缝(小上限触发超限分支);<=0 忽略。
    void setMaxBytes(qint64 maxBytes);
    qint64 maxBytes() const { return m_maxBytes; }

    // http/https/file 且 URL 合法(非相对、有协议)——供 UI 判定「这段
    // 文本/链接可抓取」,与 fetch 的准入一致。file:// 保留主要作测试缝
    // (离线模拟远端)兼本地便利;重定向禁跳 file://(见 isBlockedRedirect),
    // 故无经由跳转的本地文件读取面。
    static bool looksLikeSupportedUrl(const QUrl& url);

    // 重定向目标是否应拦截(SSRF 收敛):非 http/https,或 host 为环回/
    // 链路本地(含云 metadata 169.254.169.254)/私网/ULA 的字面 IP。域名
    // 不在此解析(不引入每跳 DNS 阻塞与 rebinding 复杂度);初始 URL 由用户
    // 显式给出,不受此限,故 IP 相机/局域网 NAS 直填仍可用。
    static bool isBlockedRedirect(const QUrl& url);

signals:
    void fetched(const QString& localPath);
    void failed(const QString& error);
    // F11 片2(additive):下载进度转发(total<=0 表示长度未知)。
    void progress(qint64 receivedBytes, qint64 totalBytes);
    // F11 片3(additive):带分型的失败(与 failed 同步并发,kind 取
    // FailKind;extHint 仅 Unsupported 有值=URL 后缀大写)。
    void failedWithKind(int kind, const QString& error, const QString& extHint);

private:
    void finish(QNetworkReply* reply);
    // 统一失败出口:failed(既有语义/同步性原样)+ failedWithKind 并发。
    void fail(FailKind kind, const QString& error,
              const QString& extHint = QString());

    QNetworkAccessManager* m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;            // F11 片2:cancel 用(在飞句柄)
    bool m_inFlight = false;                    // 单请求守卫
    qint64 m_maxBytes = 64LL * 1024 * 1024;    // 64 MiB 默认上限
};

}  // namespace janus::ui
