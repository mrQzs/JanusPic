#include "UrlImageFetcher.h"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>

namespace janus::ui {
namespace {

// 下载落地目录:系统临时区子目录,随系统清理,不污染用户图片库
// (与片F3 粘贴产物 JanusPic/pasted 同源思路)。
QString downloadDir() {
    return QDir::tempPath() + QStringLiteral("/JanusPic/downloaded");
}

// 由探测到的图像格式取扩展名(png/gif/...);jpeg→jpg 归一,空则占位。
QString extForFormat(const QByteArray& fmt) {
    const QString f = QString::fromLatin1(fmt).toLower();
    if (f.isEmpty()) return QStringLiteral("img");
    if (f == QLatin1String("jpeg")) return QStringLiteral("jpg");
    return f;
}

}  // namespace

UrlImageFetcher::UrlImageFetcher(QObject* parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)) {
    // 直连:系统代理(WPAD)自动探测可分钟级阻塞首请求(UpdateChecker 同款
    // 教训,实测 file:// 也被拖入)。看图抓取是低频用户触发,代理网络失败
    // 走 failed 即可,不值当引入探测阻塞面。
    m_nam->setProxy(QNetworkProxy::NoProxy);
}

void UrlImageFetcher::setMaxBytes(qint64 maxBytes) {
    if (maxBytes > 0) m_maxBytes = maxBytes;
}

bool UrlImageFetcher::looksLikeSupportedUrl(const QUrl& url) {
    if (!url.isValid() || url.isRelative() || url.scheme().isEmpty()) return false;
    const QString s = url.scheme().toLower();
    return s == QLatin1String("http") || s == QLatin1String("https")
           || s == QLatin1String("file");
}

void UrlImageFetcher::fetch(const QUrl& url) {
    if (m_inFlight) return;   // 在飞:忽略重复触发
    if (!looksLikeSupportedUrl(url)) {
        emit failed(QStringLiteral("不支持的链接：%1").arg(url.toString()));
        return;
    }

    QNetworkRequest req(url);
    req.setTransferTimeout(15000);   // 慢网兜底:15s 超时走 failed
    // 图片 CDN 常跳转;跟随「不降级」重定向(禁 https→http、禁跳 file:),
    // Qt6 默认即此,显式声明意图并防未来默认变更。
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    // 部分站点对空 UA 返 403;给一个中性标识降低被拒概率。
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("JanusPic"));

    m_inFlight = true;
    QNetworkReply* reply = m_nam->get(req);
    // 边下边卡上限:超过 maxBytes 立即中止,不把超大响应全读进内存。
    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, reply](qint64 received, qint64 total) {
        if ((total > 0 && total > m_maxBytes) || received > m_maxBytes)
            reply->abort();   // finished 里按 OperationCanceled 归为超限
    });
    connect(reply, &QNetworkReply::finished, this,
            [this, reply] { finish(reply); });
}

void UrlImageFetcher::finish(QNetworkReply* reply) {
    m_inFlight = false;
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
        if (reply->error() == QNetworkReply::OperationCanceledError)
            emit failed(QStringLiteral("图片过大或下载被中止"));
        else
            emit failed(reply->errorString());
        return;
    }

    const QByteArray data = reply->readAll();
    if (data.isEmpty()) {
        emit failed(QStringLiteral("下载内容为空"));
        return;
    }
    if (data.size() > m_maxBytes) {   // 无 content-length 的兜底二判
        emit failed(QStringLiteral("图片过大（超过 %1 MB）")
                        .arg(m_maxBytes / (1024 * 1024)));
        return;
    }

    // 用内容而非 URL 扩展名判定是否图像并取规范格式——URL 后缀常撒谎
    // (无扩展名/伪装/带 query),按 magic bytes 走最稳。
    QBuffer buffer;
    buffer.setData(data);
    if (!buffer.open(QIODevice::ReadOnly)) {
        emit failed(QStringLiteral("无法读取下载内容"));
        return;
    }
    QImageReader reader(&buffer);
    const QByteArray fmt = reader.format();
    if (fmt.isEmpty() || !reader.canRead()) {
        emit failed(QStringLiteral("链接内容不是可识别的图片"));
        return;
    }

    QDir dir(downloadDir());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        emit failed(QStringLiteral("无法创建临时目录：%1").arg(dir.absolutePath()));
        return;
    }

    // 文件名:优先沿用 URL 里的原名(便于识别来源),否则时间戳;扩展名
    // 一律按探测格式校正。文件系统不安全字符剔除,空则回退时间戳。
    const QString ext = extForFormat(fmt);
    QString base = QFileInfo(reply->url().path()).completeBaseName().trimmed();
    base.remove(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")));
    if (base.isEmpty())
        base = QStringLiteral("下载_%1").arg(
            QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_hhmmss")));

    QString path = dir.absoluteFilePath(QStringLiteral("%1.%2").arg(base, ext));
    for (int n = 2; QFile::exists(path); ++n)   // 冲突:追加序号,不覆盖
        path = dir.absoluteFilePath(
            QStringLiteral("%1_%2.%3").arg(base).arg(n).arg(ext));

    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size()) {
        emit failed(QStringLiteral("无法写入临时文件：%1").arg(path));
        return;
    }
    out.close();
    emit fetched(path);
}

}  // namespace janus::ui
