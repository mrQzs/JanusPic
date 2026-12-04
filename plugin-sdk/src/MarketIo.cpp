#include "MarketIo.h"
#include "MarketManifest.h"

#include "janus/base/NetworkProxyPolicy.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QTimer>

namespace janus::plugin::market::detail {
bool noLinks(QString path) {
    path = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    for (;;) {
        const QFileInfo file(path);
        if (isDisallowedLink(file, path)) return false;
        const QString parent = file.absolutePath();
        if (parent == path) return true;
        path = parent;
    }
}
bool makeDirectory(const QString& path) { return noLinks(path) && QDir().mkpath(path) && noLinks(path); }
QByteArray readFile(const QString& path, qint64 maximum, QString& error) {
    const QFileInfo info(path);
    QFile file(path);
    if (!info.isFile() || info.isSymLink() || info.isJunction() || info.size() <= 0 || info.size() > maximum
        || !file.open(QIODevice::ReadOnly)) { error = qtTrId("无法读取市场文件，或文件超过大小限制。"); return {}; }
    const auto bytes = file.read(maximum + 1);
    if (bytes.size() != info.size() || !file.atEnd()) { error = qtTrId("市场文件在读取过程中发生变化。"); return {}; }
    return bytes;
}
bool writeFile(const QString& path, const QByteArray& bytes, QString& error) {
    if (!makeDirectory(QFileInfo(path).absolutePath()) || !noLinks(path)) { error = qtTrId("插件存储路径不安全或不可写。"); return false; }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        error = qtTrId("无法写入插件文件，请检查磁盘空间。"); return false;
    }
    return true;
}
static QByteArray download(const QUrl& url, qint64 maximum, const std::atomic_bool* cancel, QString& error) {
    if (stopped(cancel)) return {};
    if (!validDownloadUrl(url)) {
        error = qtTrId("市场下载地址必须为有效的 HTTPS 地址。"); return {};
    }
    QNetworkAccessManager manager;
    janus::base::applyNetworkProxy(manager);
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    auto* reply = manager.get(request);
    reply->setReadBufferSize(256 * 1024);
    QByteArray bytes;
    QEventLoop loop;
    QTimer poll, timeout;
    poll.setInterval(50); timeout.setSingleShot(true);
    auto drain = [&] {
        while (reply->bytesAvailable() && error.isEmpty()) {
            const auto part = reply->read(128 * 1024);
            if (bytes.size() + part.size() > maximum) { error = qtTrId("市场下载超过声明的大小限制。"); reply->abort(); break; }
            bytes += part;
        }
    };
    QObject::connect(reply, &QIODevice::readyRead, &loop, drain);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&poll, &QTimer::timeout, &loop, [&] { if (stopped(cancel)) reply->abort(); });
    QObject::connect(&timeout, &QTimer::timeout, &loop, [&] { error = qtTrId("插件市场请求超时，请稍后重试。"); reply->abort(); });
    poll.start(); timeout.start(180000); loop.exec(); drain();
    if (stopped(cancel)) return {};
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (error.isEmpty() && status == 404) error = qtTrId("市场目录或插件包尚未发布，或已被移除。");
    if (error.isEmpty() && (reply->error() != QNetworkReply::NoError || status != 200))
        error = qtTrId("插件市场网络请求失败：%1").arg(reply->errorString());
    return error.isEmpty() ? bytes : QByteArray{};
}

SignedContent readSignedContent(const QString& localPath, const QUrl& remoteUrl,
                                qint64 maximum, const std::atomic_bool* cancel, QString& error) {
    SignedContent result;
    if (stopped(cancel)) return result;
    result.bytes = localPath.isEmpty() ? download(remoteUrl, maximum, cancel, error)
                                       : readFile(localPath, maximum, error);
    if (error.isEmpty() && !stopped(cancel))
        result.signature = localPath.isEmpty()
            ? download(QUrl(remoteUrl.toString() + QStringLiteral(".p7s")), MiB, cancel, error)
            : readFile(localPath + QStringLiteral(".p7s"), MiB, error);
    return result;
}

bool isDisallowedLink(const QFileInfo& file, const QString& path) {
#ifdef Q_OS_MACOS
    if (file.isSymLink() && file.absolutePath() == QLatin1String("/")
        && (path == QLatin1String("/var") || path == QLatin1String("/tmp") || path == QLatin1String("/etc"))
        && file.canonicalFilePath() == QStringLiteral("/private") + path) {
        return false;
    }
#else
    Q_UNUSED(path);
#endif
    return file.isSymLink() || file.isJunction();
}

} // namespace janus::plugin::market::detail
