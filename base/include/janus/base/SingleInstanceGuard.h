#pragma once

#include "janus/base/janus_base_export.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>

class QLocalServer;
class QLocalSocket;
class QLockFile;
class QTimer;

namespace janus::base {

// Versioned local-IPC launch intent.  Keeping the options with the paths means
// CLI switches retain their semantics when a secondary process forwards to an
// already-running primary instance.
struct JANUS_BASE_API LaunchRequest {
    QStringList paths;
    QString sortMode;
    bool descending = false;
    bool slideshow = false;
    bool fullscreen = false;
    bool browse = false;   // V3:进文件浏览窗(资源管理器「使用 JanusPic 浏览」)
    bool quit = false;     // V4:请求已运行的主实例优雅退出
    QString activationToken; // V5:Wayland XDG_ACTIVATION_TOKEN
};

// 单实例守卫:主实例持 QLockFile(锁内记录 pid,崩溃后新实例可自动抢占)
// 并监听命名 local socket(Windows named pipe / Unix 域 socket);次实例把
// 待打开路径投递给主实例后退出。
//
// 仲裁与传输分离:谁是主由 QLockFile 的进程活性判定(而非"连不连得上"
// 的脆弱判据),socket 只做路径投递。
//
// 用法(main,配置开关判定在调用方):
//   SingleInstanceGuard guard(QStringLiteral("JanusPic"));
//   if (!guard.tryBecomePrimary()) {
//       if (guard.sendToPrimary(paths)) return 0;   // 已转投主实例
//       // 有主但转投失败(主实例卡死等):退化为独立实例继续运行
//   }
//   connect(&guard, &SingleInstanceGuard::pathsReceived, ...);
class JANUS_BASE_API SingleInstanceGuard : public QObject {
    Q_OBJECT
public:
    // key 与当前用户名拼接成管道名/锁名,避免多用户会话互相串扰。
    explicit SingleInstanceGuard(const QString& key, QObject* parent = nullptr);
    ~SingleInstanceGuard() override;

    // 尝试成为主实例:锁被活进程持有则返回 false(调用方应转投后退出);
    // 否则夺锁、清理陈旧 socket 并开始监听。已是主实例时幂等返回 true。
    bool tryBecomePrimary();
    bool isPrimary() const { return m_server != nullptr; }

    // 次实例调用:把路径列表投递给主实例(空列表 = 仅请求激活窗口)。
    // 阻塞至写入完成或超时;连不上/写失败返回 false。主实例刚夺锁尚未
    // 完成 listen 的启动窗口由内部短退避重试覆盖,直至 timeoutMs 用尽。
    bool sendToPrimary(const QStringList& paths, int timeoutMs = 2000);
    bool sendRequestToPrimary(const LaunchRequest& request, int timeoutMs = 2000);

    QString serverName() const { return m_serverName; }
    // tryBecomePrimary() 返回 false 的具体原因(日志用):有活主实例持锁 /
    // 锁初始化失败(权限等)/ listen 失败。
    QString lastError() const { return m_lastError; }

signals:
    // 主实例收到一次投递;paths 为空表示仅激活窗口。
    void pathsReceived(const QStringList& paths);
    void requestReceived(const janus::base::LaunchRequest& request);

private:
    void onNewConnection();
    void tryReadFrom(QLocalSocket* client, QTimer* watchdog);

    QString m_serverName;
    QString m_lockPath;
    QString m_lastError;
    std::unique_ptr<QLockFile> m_lock;
    QLocalServer* m_server = nullptr;
};

}  // namespace janus::base

Q_DECLARE_METATYPE(janus::base::LaunchRequest)
