#pragma once

#include <QObject>
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QUrl>

class QNetworkAccessManager;

namespace janus::ui {

struct UpdateArtifact {
    QUrl url;
    QByteArray sha256Hex;
    qint64 size = 0;
    QString signature;

    bool isUsable() const {
        return url.isValid() && !sha256Hex.isEmpty() && size > 0
            && (signature == QLatin1String("authenticode")
                || signature == QLatin1String("codesign"));
    }

    bool isPortableUsable() const {
        return url.isValid() && !sha256Hex.isEmpty() && size > 0
            && (signature == QLatin1String("cms-detached")
                || signature == QLatin1String("authenticode")
                || signature == QLatin1String("codesign"));
    }
};

struct UpdateRelease {
    QString version;
    QUrl releaseNotesUrl;
    QStringList notes;   // B11-04 更新要点(清单 notes,可缺省;纯文本,已截断)
    UpdateArtifact installer;
    UpdateArtifact portable;
    UpdateArtifact darwinArm64Dmg;
    UpdateArtifact darwinArm64App;
    UpdateArtifact darwinX64Dmg;
    UpdateArtifact darwinX64App;

    const UpdateArtifact& hostInstallerArtifact() const noexcept {
#if defined(Q_OS_MACOS)
#if defined(Q_PROCESSOR_ARM_64)
        if (darwinArm64Dmg.isUsable()) return darwinArm64Dmg;
#else
        if (darwinX64Dmg.isUsable()) return darwinX64Dmg;
#endif
#endif
        return installer;
    }

    const UpdateArtifact& hostSeamlessArchiveArtifact() const noexcept {
#if defined(Q_OS_MACOS)
#if defined(Q_PROCESSOR_ARM_64)
        if (darwinArm64App.isPortableUsable()) return darwinArm64App;
#else
        if (darwinX64App.isPortableUsable()) return darwinX64App;
#endif
#endif
        return portable;
    }
};

// A4 检查更新:拉取 schema 1 正式清单(版本、发布页、签名安装器元数据),
// 同时兼容旧版 {"version":"x.y.z","url":"下载页"} 清单。网络/
// 解析失败走 failed(调用方决定提示或静默),不阻塞 UI。端点可为 file://
// (仅用于测试本地清单；安装器下载另有显式测试门禁)。
class UpdateChecker : public QObject {
    Q_OBJECT
public:
    explicit UpdateChecker(QObject* parent = nullptr);

    // 版本清单响应大小上限:清单是极小 JSON,1MiB 已极宽松。超限即中止/失败,
    // 防被攻陷/恶意端点返回巨量响应耗尽内存(审查发现 O2)。
    static constexpr qint64 kMaxManifestBytes = 1 << 20;   // 1 MiB
    static constexpr qint64 kMaxArtifactBytes = qint64(512) << 20; // 512 MiB

    static QUrl officialEndpoint();
    // Resolves the optional developer override.  Empty values and the
    // placeholder shipped by pre-release builds are migrated to the official
    // GitHub release endpoint; any other value is returned for check() to
    // validate normally.
    static QUrl configuredEndpoint(const QString& configuredValue);

    // 发起一次检查;在飞期间的再次调用被忽略(单请求语义,防重复弹窗
    // 与旧结果覆盖)。currentVersion 形如 "2.0.0"。
    void check(const QUrl& endpoint, const QString& currentVersion);

signals:
    void releaseAvailable(const janus::ui::UpdateRelease& release);
    void newerAvailable(const QString& version, const QString& downloadUrl);
    void upToDate();
    void failed(const QString& error);

private:
    QNetworkAccessManager* m_nam = nullptr;
    bool m_inFlight = false;   // 单请求守卫
};

}  // namespace janus::ui

Q_DECLARE_METATYPE(janus::ui::UpdateRelease)
