#include <QCoreApplication>
#include "UpdateChecker.h"
#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include "janus/base/NetworkProxyPolicy.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QVersionNumber>
#include <QRegularExpression>
#include <cmath>
#include <memory>

namespace janus::ui {

namespace {

// 清单不可信:只收字符串、去空白、限条数和长度(界面按纯文本显示)。
QStringList manifestNotes(const QJsonValue& value) {
    constexpr int kMaxNotes = 8;
    constexpr int kMaxNoteChars = 160;
    QStringList notes;
    for (const QJsonValue& item : value.toArray()) {
        const QString note = item.toString().simplified();
        if (note.isEmpty()) continue;
        notes << note.left(kMaxNoteChars);
        if (notes.size() == kMaxNotes) break;
    }
    return notes;
}

}  // namespace

UpdateChecker::UpdateChecker(QObject* parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)) {
    // 直连:Windows 系统代理(WPAD)自动探测可在部分环境阻塞分钟级,
    // 会卡死首次请求(实测 file:// 也被拖入)。统一策略默认直连,并支持显式代理配置。
    janus::base::applyNetworkProxy(*m_nam);
}

QUrl UpdateChecker::officialEndpoint() {
    return QUrl(QStringLiteral(
        "https://github.com/mrQzs/JanusPic/releases/latest/download/latest.json"));
}

QUrl UpdateChecker::configuredEndpoint(const QString& configuredValue) {
    const QUrl candidate(configuredValue.trimmed());
    static const QUrl legacyPlaceholder(
        QStringLiteral("https://janus.local/updates/latest.json"));
    if (candidate.isEmpty() || candidate == legacyPlaceholder)
        return officialEndpoint();
    return candidate;
}

void UpdateChecker::check(const QUrl& endpoint, const QString& currentVersion) {
    if (m_inFlight) return;   // 在飞:忽略重复触发(Codex 审核中级项)
    const bool remoteHttps =
        endpoint.scheme().compare(QLatin1String("https"),
                                  Qt::CaseInsensitive) == 0
        && !endpoint.host().isEmpty();
    if (!endpoint.isValid() || (!remoteHttps && !endpoint.isLocalFile())) {
        emit failed(qtTrId("无效的更新端点"));
        return;
    }
    qsizetype currentConsumed = 0;
    const QVersionNumber current =
        QVersionNumber::fromString(currentVersion, &currentConsumed);
    if (current.isNull() || currentConsumed != currentVersion.size()) {
        // 空/畸形当前版本会把任何清单误判成"有新版":显式失败并留痕。
        emit failed(qtTrId("当前版本号缺失"));
        return;
    }
    QNetworkRequest req(endpoint);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral("JanusPic/%1 update-checker")
                      .arg(currentVersion));
    req.setTransferTimeout(8000);   // 慢网兜底:8s 超时走 failed
    janus::base::applyNetworkProxy(*m_nam);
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
            [this, reply, buf, current] {
        m_inFlight = false;
        // Most backends emit readyRead before finished, but consume any tail
        // bytes defensively so a short final chunk cannot be omitted from the
        // parsed (and size-limited) manifest.
        buf->append(reply->readAll());
        reply->deleteLater();
        if (buf->size() > kMaxManifestBytes) {   // 超限(含因超限而 abort)
            emit failed(qtTrId("更新清单过大"));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit failed(reply->errorString());
            return;
        }
        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(*buf, &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            emit failed(qtTrId("版本清单格式错误"));
            return;
        }
        const QJsonObject root = doc.object();
        const bool structuredManifest = root.contains(QStringLiteral("schema"));
        if (structuredManifest
            && root.value(QStringLiteral("schema")).toInt(-1) != 1) {
            emit failed(qtTrId("不支持的更新清单版本"));
            return;
        }
        const QString latest = root.value(QStringLiteral("version")).toString();
        // 下载 URL 仅接受 https(审查发现 O2):清单内容不可信,file:///evil.exe
        // 会经上层 QDesktopServices::openUrl→ShellExecute 执行本地文件;非 https
        // 一律置空(仍报新版,只是不带危险链接)。
        const auto httpsUrl = [](const QJsonValue& value) -> QUrl {
            const QUrl parsed(value.toString());
            return parsed.isValid()
                    && parsed.scheme().compare(QLatin1String("https"),
                                               Qt::CaseInsensitive) == 0
                    && !parsed.host().isEmpty()
                ? parsed : QUrl{};
        };
        QUrl releaseNotes = httpsUrl(root.value(QStringLiteral("releaseNotesUrl")));
        if (releaseNotes.isEmpty())
            releaseNotes = httpsUrl(root.value(QStringLiteral("url"))); // v0 compatibility
        // 清单版本必须被完整消费("2.0.0-beta"/"abc" 均判格式错,显式
        // failed 而非静默误判——Codex 审核中级项)。
        qsizetype consumed = 0;
        const QVersionNumber v = QVersionNumber::fromString(latest, &consumed);
        if (latest.isEmpty() || v.isNull() || consumed != latest.size()) {
            emit failed(qtTrId("版本清单格式错误"));
            return;
        }
        UpdateRelease release;
        release.version = latest;
        release.releaseNotesUrl = releaseNotes;
        release.notes = manifestNotes(root.value(QStringLiteral("notes")));
        const QJsonValue artifactValue =
            root.value(QStringLiteral("artifacts")).toObject().value(
                QStringLiteral("windows-x64-installer"));
        if (structuredManifest && !artifactValue.isObject()) {
            emit failed(qtTrId("安装器信息或签名声明无效"));
            return;
        }
        if (!artifactValue.isUndefined()) {
            const QJsonObject artifact = artifactValue.toObject();
            release.installer.url = httpsUrl(artifact.value(QStringLiteral("url")));
            release.installer.sha256Hex =
                artifact.value(QStringLiteral("sha256")).toString()
                    .trimmed().toLatin1().toLower();
            const double size = artifact.value(QStringLiteral("size")).toDouble(-1);
            if (size > 0 && size <= double(kMaxArtifactBytes)
                && size == std::floor(size))
                release.installer.size = qint64(size);
            release.installer.signature =
                artifact.value(QStringLiteral("signature")).toString().toLower();
            static const QRegularExpression kSha256(
                QStringLiteral("^[0-9a-f]{64}$"));
            if (!release.installer.url.isValid()
                || !kSha256.match(QString::fromLatin1(
                        release.installer.sha256Hex)).hasMatch()
                || release.installer.size <= 0
                || release.installer.signature != QLatin1String("authenticode")) {
                emit failed(qtTrId("安装器信息或签名声明无效"));
                return;
            }
        }

        if (QVersionNumber::compare(v, current) > 0) {
            emit releaseAvailable(release);
            const QUrl fallback = !release.releaseNotesUrl.isEmpty()
                ? release.releaseNotesUrl : release.installer.url;
            emit newerAvailable(latest, fallback.toString());
        } else {
            emit upToDate();
        }
    });
}

}  // namespace janus::ui
