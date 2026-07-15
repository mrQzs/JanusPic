#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;

namespace janus::ui {

// A4 检查更新:拉取版本清单 JSON({"version":"x.y.z","url":"下载页"}),
// 与当前版本比对后发信号。网络/解析失败走 failed(调用方决定提示或
// 静默),不阻塞 UI。端点可为 file:// (测试用本地清单模拟)。
class UpdateChecker : public QObject {
    Q_OBJECT
public:
    explicit UpdateChecker(QObject* parent = nullptr);

    // 版本清单响应大小上限:清单是极小 JSON,1MiB 已极宽松。超限即中止/失败,
    // 防被攻陷/恶意端点返回巨量响应耗尽内存(审查发现 O2)。
    static constexpr qint64 kMaxManifestBytes = 1 << 20;   // 1 MiB

    // 发起一次检查;在飞期间的再次调用被忽略(单请求语义,防重复弹窗
    // 与旧结果覆盖)。currentVersion 形如 "2.0.0"。
    void check(const QUrl& endpoint, const QString& currentVersion);

signals:
    void newerAvailable(const QString& version, const QString& downloadUrl);
    void upToDate();
    void failed(const QString& error);

private:
    QNetworkAccessManager* m_nam = nullptr;
    bool m_inFlight = false;   // 单请求守卫
};

}  // namespace janus::ui
