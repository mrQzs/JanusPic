#include "UpdateChecker.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QVersionNumber>

#include <memory>

namespace janus::ui {

UpdateChecker::UpdateChecker(QObject* parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)) {
    // 直连:Windows 系统代理(WPAD)自动探测可在部分环境阻塞分钟级,
    // 会卡死首次请求(实测 file:// 也被拖入)。更新检查是低频单请求,
    // 代理网络下失败静默即可,不值当为它引入探测阻塞面。
    m_nam->setProxy(QNetworkProxy::NoProxy);
}

void UpdateChecker::check(const QUrl& endpoint, const QString& currentVersion) {
    if (m_inFlight) return;   // 在飞:忽略重复触发(Codex 审核中级项)
    if (!endpoint.isValid()) {
        emit failed(QStringLiteral("无效的更新端点"));
        return;
    }
    if (QVersionNumber::fromString(currentVersion).isNull()) {
        // 空/畸形当前版本会把任何清单误判成"有新版":显式失败并留痕。
        emit failed(QStringLiteral("当前版本号缺失"));
        return;
    }
    QNetworkRequest req(endpoint);
    req.setTransferTimeout(8000);   // 慢网兜底:8s 超时走 failed
    m_inFlight = true;
    QNetworkReply* reply = m_nam->get(req);
    // 大小上限须在 Qt 把整个响应缓入无界内部缓冲之前生效(审查发现 O2):
    // ①setReadBufferSize 给内部缓冲封顶(超出即背压,不无界堆积);②readyRead
    // 逐块排空并累计,越过上限立即 abort。恶意/被攻陷端点无法靠巨量响应耗内存。
    reply->setReadBufferSize(kMaxManifestBytes + 1);
    auto buf = std::make_shared<QByteArray>();
    connect(reply, &QNetworkReply::readyRead, reply, [reply, buf]() {
        buf->append(reply->readAll());
        if (buf->size() > kMaxManifestBytes) reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, buf, currentVersion] {
        m_inFlight = false;
        reply->deleteLater();
        if (buf->size() > kMaxManifestBytes) {   // 超限(含因超限而 abort)
            emit failed(QStringLiteral("更新清单过大"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(reply->errorString());
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(*buf);
        const QString latest = doc.object().value(QStringLiteral("version"))
                                   .toString();
        // 下载 URL 仅接受 https(审查发现 O2):清单内容不可信,file:///evil.exe
        // 会经上层 QDesktopServices::openUrl→ShellExecute 执行本地文件;非 https
        // 一律置空(仍报新版,只是不带危险链接)。
        const QString rawUrl = doc.object().value(QStringLiteral("url")).toString();
        const QUrl parsed(rawUrl);
        const QString url =
            (parsed.isValid()
             && parsed.scheme().compare(QLatin1String("https"),
                                        Qt::CaseInsensitive) == 0)
                ? rawUrl : QString();
        // 清单版本必须被完整消费("2.0.0-beta"/"abc" 均判格式错,显式
        // failed 而非静默误判——Codex 审核中级项)。
        qsizetype consumed = 0;
        const QVersionNumber v = QVersionNumber::fromString(latest, &consumed);
        if (latest.isEmpty() || v.isNull() || consumed != latest.size()) {
            emit failed(QStringLiteral("版本清单格式错误"));
            return;
        }
        const QVersionNumber cur = QVersionNumber::fromString(currentVersion);
        if (QVersionNumber::compare(v, cur) > 0)
            emit newerAvailable(latest, url);
        else
            emit upToDate();
    });
}

}  // namespace janus::ui
