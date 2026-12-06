#include "janus/base/SingleInstanceGuard.h"
#include "BasePlatformHooks.h"
#include <QCryptographicHash>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QThread>
#include <QTimer>
#include <algorithm>

namespace janus::base {
namespace {

// 协议(有意保持极简,非安全边界——对端是同用户本地进程):
//   一连接一帧,帧 = magic + QStringList(QDataStream Qt_6_0),发送端写完后断连;
//   帧后尾随数据随连接销毁丢弃,同连接第二帧不支持(本方客户端每次
//   投递都新建连接,不会出现)。
constexpr quint32 kProtocolMagic = 0x4A505349;   // "JPSI"
constexpr quint32 kProtocolMagicV2 = 0x4A505332; // "JPS2"
constexpr quint32 kProtocolMagicV3 = 0x4A505333; // "JPS3":V2 + browse
constexpr quint32 kProtocolMagicV4 = 0x4A505334; // "JPS4":V3 + quit
constexpr quint32 kProtocolMagicV5 = 0x4A505335; // "JPS5":V4 + activationToken
// 单帧上限:路径列表远小于 1MB。异常对端声明超大长度时,数据会持续
// 累积在读缓冲(QDataStream 事务反复回滚等待),此上限触发前置切断。
constexpr qint64 kMaxFrameBytes = 1 << 20;
// 半包看门狗:异常对端(空连/只发半帧)不得长期占用连接资源。
constexpr int kClientTimeoutMs = 5000;
// 主实例夺锁到 listen 就绪之间存在窗口:次实例连接失败时短退避重试。
constexpr int kConnectRetryDelayMs = 50;

}  // namespace

SingleInstanceGuard::SingleInstanceGuard(const QString& key, QObject* parent)
    : QObject(parent) {
    const QString user = qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"));
    const QString baseName = user.isEmpty() ? key : (key + QLatin1Char('-') + user);
    const QString xdgRuntimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR");
    const QString runtimeDir = platform::platformIpcRuntimeDir(user, xdgRuntimeDir);
    if (runtimeDir.isEmpty()) {
        m_serverName = baseName;
        m_lockPath = QDir::temp().filePath(baseName + QStringLiteral(".lock"));
    } else {
        const QString sockPath = QDir(runtimeDir).filePath(baseName);
        if (QFile::encodeName(sockPath).size() < 96) {
            m_serverName = sockPath;
            m_lockPath = sockPath + QStringLiteral(".lock");
        } else {
            const QString shortName = QString::fromLatin1(
                QCryptographicHash::hash(baseName.toUtf8(), QCryptographicHash::Sha256)
                    .toHex()
                    .left(16));
            const QString shortSock = QDir(runtimeDir).filePath(shortName);
            if (QFile::encodeName(shortSock).size() < 96) {
                m_serverName = shortSock;
                m_lockPath = shortSock + QStringLiteral(".lock");
            } else {
                const QString fallbackDir = platform::platformFallbackShortIpcDir();
                const QString fallbackHash = QString::fromLatin1(
                    QCryptographicHash::hash((runtimeDir + QLatin1Char('/') + baseName).toUtf8(),
                                             QCryptographicHash::Sha256)
                        .toHex()
                        .left(16));
                m_lockPath = QDir(runtimeDir).filePath(shortName + QStringLiteral(".lock"));
                if (!fallbackDir.isEmpty()) {
                    const QString fallbackSock = QDir(fallbackDir).filePath(
                        QStringLiteral("jp-") + fallbackHash + QStringLiteral(".sock"));
                    m_serverName = QFile::encodeName(fallbackSock).size() < 96
                        ? fallbackSock
                        : (QStringLiteral("jp-") + fallbackHash + QStringLiteral(".sock"));
                } else {
                    m_serverName = baseName + QStringLiteral(".sock");
                }
            }
        }
    }
}

SingleInstanceGuard::~SingleInstanceGuard() = default;   // QLockFile 析构自动解锁

bool SingleInstanceGuard::tryBecomePrimary() {
    if (m_server) return true;

    // 1) QLockFile 仲裁:锁内记录 pid,持有进程已死则 Qt 自动判残留并
    //    抢占;活主实例持锁则立即失败。不用"连接超时"猜测残留——那会
    //    在主实例忙时误删活跃 socket 造成双主(Codex 审核高危项)。
    auto lock = std::make_unique<QLockFile>(m_lockPath);
    lock->setStaleLockTime(0);   // 纯按 pid 活性判残留,不按锁文件年龄
    if (!lock->tryLock(0)) {
        // 区分失败原因(Codex 复核中级项):LockFailedError 才是"有活主";
        // 权限/未知错误按同一 false 返回(调用方转投失败后自然退化为独立
        // 实例,行为安全),但留下准确日志线索。
        m_lastError = lock->error() == QLockFile::LockFailedError
            ? QStringLiteral("primary instance holds the lock")
            : QStringLiteral("lock init failed (QLockFile error %1)")
                  .arg(int(lock->error()));
        return false;
    }

    // 2) 已确认唯一主:清理崩溃残留的 socket 名(Unix 删残留文件;
    //    Windows 管道随进程消亡,为 no-op)后监听。
    QLocalServer::removeServer(m_serverName);
    auto* server = new QLocalServer(this);
    if (!server->listen(m_serverName)) {
        // 极端(权限/命名冲突):按"非主"处理,调用方转投失败后会退化
        // 为独立实例继续运行,不阻断启动。
        m_lastError = QStringLiteral("listen failed: %1")
                          .arg(server->errorString());
        delete server;
        return false;
    }
    connect(server, &QLocalServer::newConnection,
            this, &SingleInstanceGuard::onNewConnection);
    m_lock = std::move(lock);
    m_server = server;
    m_lastError.clear();
    return true;
}

bool SingleInstanceGuard::sendToPrimary(const QStringList& paths, int timeoutMs) {
    LaunchRequest request;
    request.paths = paths;
    return sendRequestToPrimary(request, timeoutMs);
}

bool SingleInstanceGuard::sendRequestToPrimary(const LaunchRequest& request,
                                               int timeoutMs) {
    QDeadlineTimer deadline(timeoutMs);
    QLocalSocket sock;
    for (;;) {   // 覆盖主实例"已夺锁未 listen"的启动窗口(Codex 复核高危项)
        sock.connectToServer(m_serverName);
        const int slice = int(std::min<qint64>(250, deadline.remainingTime()));
        if (slice > 0 && sock.waitForConnected(slice)) break;
        sock.abort();
        if (deadline.hasExpired()) return false;
        QThread::msleep(kConnectRetryDelayMs);
    }

    QByteArray blob;
    {
        QDataStream out(&blob, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_6_0);
        out << kProtocolMagicV5 << request.paths << request.sortMode
            << request.descending << request.slideshow << request.fullscreen
            << request.browse << request.quit << request.activationToken;
    }
    if (sock.write(blob) != blob.size()) return false;
    while (sock.bytesToWrite() > 0) {
        const bool progressed = sock.waitForBytesWritten(
            int(std::max<qint64>(1, deadline.remainingTime())));
        // A synchronous/very fast write can drain the buffer before the wait.
        if (!progressed && (sock.bytesToWrite() > 0
                            || sock.state() == QLocalSocket::UnconnectedState))
            return false;
    }
    sock.disconnectFromServer();
    if (sock.state() != QLocalSocket::UnconnectedState)
        sock.waitForDisconnected(int(std::max<qint64>(1, deadline.remainingTime())));
    return true;
}

void SingleInstanceGuard::onNewConnection() {
    while (QLocalSocket* client = m_server->nextPendingConnection()) {
        // 看门狗:超时未凑齐一帧(空连/半帧对端)直接切断。
        auto* watchdog = new QTimer(client);
        watchdog->setSingleShot(true);
        connect(watchdog, &QTimer::timeout, client, [client] {
            client->abort();
            client->deleteLater();
        });
        watchdog->start(kClientTimeoutMs);

        // readyRead 逐次尝试整包读取;对端写完即断开时,断开前缓冲里的
        // 数据仍会先派发 readyRead,故不会丢包。
        connect(client, &QLocalSocket::readyRead, this,
                [this, client, watchdog] { tryReadFrom(client, watchdog); });
        connect(client, &QLocalSocket::disconnected,
                client, &QObject::deleteLater);

        tryReadFrom(client, watchdog);   // 连接队列里可能已带数据
    }
}

void SingleInstanceGuard::tryReadFrom(QLocalSocket* client, QTimer* watchdog) {
    if (client->bytesAvailable() > kMaxFrameBytes) {   // 超大帧:切断保护
        watchdog->stop();
        client->abort();
        client->deleteLater();
        return;
    }

    // QDataStream 事务:半包时回滚读位置,等下一次 readyRead 续读。
    QDataStream in(client);
    in.setVersion(QDataStream::Qt_6_0);
    in.startTransaction();
    quint32 magic = 0;
    QStringList paths;
    LaunchRequest request;
    in >> magic;
    if (magic == kProtocolMagic) {
        in >> paths;
        request.paths = paths;
    } else if (magic == kProtocolMagicV2 || magic == kProtocolMagicV3
               || magic == kProtocolMagicV4 || magic == kProtocolMagicV5) {
        in >> request.paths >> request.sortMode >> request.descending
           >> request.slideshow >> request.fullscreen;
        if (magic == kProtocolMagicV3 || magic == kProtocolMagicV4 || magic == kProtocolMagicV5)
            in >> request.browse;
        if (magic == kProtocolMagicV4 || magic == kProtocolMagicV5)
            in >> request.quit;
        if (magic == kProtocolMagicV5)
            in >> request.activationToken;
        paths = request.paths;
    }
    if (!in.commitTransaction()) return;

    watchdog->stop();           // 整帧已收:先停看门狗再收尾,边界显式
    client->disconnect(this);   // 退订避免重复触发
    if (magic == kProtocolMagic || magic == kProtocolMagicV2
        || magic == kProtocolMagicV3 || magic == kProtocolMagicV4
        || magic == kProtocolMagicV5) {
        // Windows can observe the receiver's close before the sender observes
        // its completed pipe write. Keep the accepted connection alive until
        // the sender disconnects; otherwise a delivered request reports failure.
        // The existing disconnected->deleteLater hook still owns cleanup. Bound
        // both idle lifetime and unread trailing data for peers that never close.
        client->setReadBufferSize(kMaxFrameBytes);
        watchdog->start(kClientTimeoutMs);
        if (!request.browse && !request.quit) emit pathsReceived(paths);   // compatibility signal(浏览/退出请求不是「打开」)
        emit requestReceived(request);   // full CLI intent
    } else {
        client->deleteLater();
    }
}

}  // namespace janus::base
