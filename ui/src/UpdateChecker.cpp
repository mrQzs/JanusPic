#include "UpdateChecker.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QVersionNumber>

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
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, currentVersion] {
        m_inFlight = false;
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(reply->errorString());
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QString latest = doc.object().value(QStringLiteral("version"))
                                   .toString();
        const QString url = doc.object().value(QStringLiteral("url")).toString();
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
