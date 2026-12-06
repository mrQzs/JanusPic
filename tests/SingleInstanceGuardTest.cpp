#include "janus/base/SingleInstanceGuard.h"
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QLocalSocket>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest/QtTest>
#include <future>
#include <latch>

using janus::base::SingleInstanceGuard;
using janus::base::LaunchRequest;

class SingleInstanceGuardTest : public QObject {
    Q_OBJECT

    // 每用例唯一 key:避免与并行测试进程或历史崩溃残留的管道冲突。
    static QString freshKey() {
        return QStringLiteral("janus-test-")
            + QUuid::createUuid().toString(QUuid::Id128).left(16);
    }

    // 真实场景里主/次实例是两个进程:主实例事件循环持续在跑。单进程
    // 测试里 sendToPrimary 的阻塞 wait 会饿死同线程的 server accept,
    // 故放到工作线程发送,主线程用 QTRY_* 驱动事件循环接收。
    static std::future<bool> sendAsync(SingleInstanceGuard& g,
                                       const QStringList& paths) {
        return std::async(std::launch::async,
                          [&g, paths] { return g.sendToPrimary(paths); });
    }

private slots:
    void firstBecomesPrimary() {
        SingleInstanceGuard g(freshKey());
        QVERIFY(g.tryBecomePrimary());
        QVERIFY(g.isPrimary());
        QVERIFY(g.tryBecomePrimary());   // 幂等:再次调用仍为主
    }

    void secondSeesPrimary() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        SingleInstanceGuard second(key);
        QVERIFY(!second.tryBecomePrimary());
        QVERIFY(!second.isPrimary());
    }

    void pathsDeliveredToPrimary() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy spy(&primary, &SingleInstanceGuard::pathsReceived);

        SingleInstanceGuard second(key);
        QVERIFY(!second.tryBecomePrimary());
        const QStringList paths{QStringLiteral("C:/图 片/a b.jpg"),
                                QStringLiteral("C:/b.png")};
        auto sent = sendAsync(second, paths);

        QTRY_COMPARE(spy.count(), 1);
        QVERIFY(sent.get());
        QCOMPARE(spy.at(0).at(0).toStringList(), paths);
    }

    void structuredLaunchIntentDeliveredToPrimary() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy requestSpy(&primary, &SingleInstanceGuard::requestReceived);

        SingleInstanceGuard second(key);
        QVERIFY(!second.tryBecomePrimary());
        LaunchRequest request;
        request.paths = {QStringLiteral("C:/photos/a.jpg")};
        request.sortMode = QStringLiteral("mtime");
        request.descending = true;
        request.slideshow = true;
        auto sent = std::async(std::launch::async, [&second, request] {
            return second.sendRequestToPrimary(request);
        });

        QTRY_COMPARE(requestSpy.count(), 1);
        QVERIFY(sent.get());
        const LaunchRequest received =
            qvariant_cast<LaunchRequest>(requestSpy.takeFirst().at(0));
        QCOMPARE(received.paths, request.paths);
        QCOMPARE(received.sortMode, QStringLiteral("mtime"));
        QVERIFY(received.descending);
        QVERIFY(received.slideshow);
        QVERIFY(!received.fullscreen);
    }

    void emptySendMeansActivateOnly() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy spy(&primary, &SingleInstanceGuard::pathsReceived);

        SingleInstanceGuard second(key);
        QVERIFY(!second.tryBecomePrimary());
        auto sent = sendAsync(second, {});

        QTRY_COMPARE(spy.count(), 1);
        QVERIFY(sent.get());
        QVERIFY(spy.at(0).at(0).toStringList().isEmpty());
    }

    void twoSendsArriveSeparately() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy spy(&primary, &SingleInstanceGuard::pathsReceived);

        SingleInstanceGuard second(key);
        QVERIFY(!second.tryBecomePrimary());
        auto sent1 = sendAsync(second, {QStringLiteral("1.jpg")});
        QTRY_COMPARE(spy.count(), 1);
        QVERIFY(sent1.get());
        auto sent2 = sendAsync(second, {QStringLiteral("2.jpg")});
        QTRY_COMPARE(spy.count(), 2);
        QVERIFY(sent2.get());

        QCOMPARE(spy.at(0).at(0).toStringList(),
                 QStringList{QStringLiteral("1.jpg")});
        QCOMPARE(spy.at(1).at(0).toStringList(),
                 QStringList{QStringLiteral("2.jpg")});
    }

    void sendWithoutPrimaryFails() {
        SingleInstanceGuard g(freshKey());
        QVERIFY(!g.sendToPrimary({QStringLiteral("x.jpg")}, 200));
    }

    void sendRetriesUntilServerReady() {
        // 主实例"已夺锁未 listen"的启动窗口:次实例的重试应覆盖它。
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        SingleInstanceGuard second(key);
        auto sent = sendAsync(second, {QStringLiteral("late.jpg")});   // 此刻无 server
        QTest::qWait(200);
        QVERIFY(primary.tryBecomePrimary());   // 200ms 后 server 才就绪
        QSignalSpy spy(&primary, &SingleInstanceGuard::pathsReceived);
        QTRY_COMPARE(spy.count(), 1);
        QVERIFY(sent.get());
        QCOMPARE(spy.at(0).at(0).toStringList(),
                 QStringList{QStringLiteral("late.jpg")});
    }

    void primaryReleasedOnDestroy() {
        const QString key = freshKey();
        {
            SingleInstanceGuard first(key);
            QVERIFY(first.tryBecomePrimary());
        }
        SingleInstanceGuard next(key);
        QVERIFY(next.tryBecomePrimary());   // 锁与 server 随析构释放,可再夺主
    }

    void malformedMagicIgnoredServerSurvives() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy spy(&primary, &SingleInstanceGuard::pathsReceived);

        {   // 原始 socket 直写错误魔数帧:不得触发信号,server 不得受损
            QLocalSocket raw;
            raw.connectToServer(primary.serverName());
            QVERIFY(raw.waitForConnected(2000));
            QByteArray blob;
            QDataStream out(&blob, QIODevice::WriteOnly);
            out.setVersion(QDataStream::Qt_6_0);
            out << quint32(0xDEADBEEF)
                << QStringList{QStringLiteral("evil.jpg")};
            raw.write(blob);
            raw.flush();
            QTest::qWait(100);   // 跑事件循环让 server 消化
            QCOMPARE(spy.count(), 0);
        }

        SingleInstanceGuard second(key);   // 正常投递仍然工作
        QVERIFY(!second.tryBecomePrimary());
        auto sent = sendAsync(second, {QStringLiteral("ok.jpg")});
        QTRY_COMPARE(spy.count(), 1);
        QVERIFY(sent.get());
        QCOMPARE(spy.at(0).at(0).toStringList(),
                 QStringList{QStringLiteral("ok.jpg")});
    }

    void chunkedFrameStillDelivered() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy spy(&primary, &SingleInstanceGuard::pathsReceived);

        QByteArray blob;
        {
            QDataStream out(&blob, QIODevice::WriteOnly);
            out.setVersion(QDataStream::Qt_6_0);
            out << quint32(0x4A505349)   // kProtocolMagic("JPSI")
                << QStringList{QStringLiteral("分块到达.jpg")};
        }
        QLocalSocket raw;
        raw.connectToServer(primary.serverName());
        QVERIFY(raw.waitForConnected(2000));
        const int half = int(blob.size()) / 2;
        raw.write(blob.constData(), half);          // 半包:事务应回滚等待
        raw.flush();
        QTest::qWait(100);
        QCOMPARE(spy.count(), 0);
        raw.write(blob.constData() + half, blob.size() - half);   // 续包
        raw.flush();
        QTRY_COMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toStringList(),
                 QStringList{QStringLiteral("分块到达.jpg")});
    }

    void acceptedFrameWaitsForSenderDisconnect() {
        SingleInstanceGuard primary(freshKey());
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy spy(&primary, &SingleInstanceGuard::pathsReceived);
        QLocalSocket sender;
        sender.connectToServer(primary.serverName());
        QVERIFY(sender.waitForConnected(2000));
        QByteArray blob;
        QDataStream out(&blob, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_6_0);
        out << quint32(0x4A505349) << QStringList{QStringLiteral("fast.jpg")};
        QCOMPARE(sender.write(blob), blob.size());
        sender.flush();
        QTRY_COMPARE(spy.count(), 1);
        // Deliver DeferredDelete/pipe notifications too: accepting a frame
        // must not close the receiver before the sender observes write completion.
        QTest::qWait(20);
        QCOMPARE(sender.state(), QLocalSocket::ConnectedState);
        sender.disconnectFromServer();
        QTRY_COMPARE(sender.state(), QLocalSocket::UnconnectedState);
    }

    void oversizedFrameCutOff() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy spy(&primary, &SingleInstanceGuard::pathsReceived);

        {   // 2MB 垃圾流:超过单帧上限应被切断,不 emit、不影响后续
            QLocalSocket raw;
            raw.connectToServer(primary.serverName());
            QVERIFY(raw.waitForConnected(2000));
            const QByteArray junk(2 * 1024 * 1024, 'x');
            raw.write(junk);
            raw.flush();
            QTRY_VERIFY(raw.state() != QLocalSocket::ConnectedState
                        || raw.bytesToWrite() == 0);
            QTest::qWait(100);
            QCOMPARE(spy.count(), 0);
        }

        SingleInstanceGuard second(key);   // server 仍健康
        QVERIFY(!second.tryBecomePrimary());
        auto sent = sendAsync(second, {QStringLiteral("after.jpg")});
        QTRY_COMPARE(spy.count(), 1);
        QVERIFY(sent.get());
    }

    void concurrentElectionPicksExactlyOne() {
        const QString key = freshKey();
        // guard 全程活在各自线程(QLocalServer 以 guard 为 parent,须同
        // 线程创建);两道 latch 保证判定发生在双方都存活的窗口内。
        std::latch created(2);
        std::latch judged(2);
        auto elect = [&] {
            SingleInstanceGuard g(key);
            created.arrive_and_wait();
            const bool primary = g.tryBecomePrimary();
            judged.arrive_and_wait();
            return primary;
        };
        auto fa = std::async(std::launch::async, elect);
        auto fb = std::async(std::launch::async, elect);
        QCOMPARE(int(fa.get()) + int(fb.get()), 1);   // 恰一个夺主
    }

    void quitLaunchIntentDeliveredToPrimary() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy pathsSpy(&primary, &SingleInstanceGuard::pathsReceived);
        QSignalSpy requestSpy(&primary, &SingleInstanceGuard::requestReceived);

        SingleInstanceGuard second(key);
        QVERIFY(!second.tryBecomePrimary());
        LaunchRequest request;
        request.quit = true;
        auto sent = std::async(std::launch::async, [&second, request] {
            return second.sendRequestToPrimary(request);
        });

        QTRY_COMPARE(requestSpy.count(), 1);
        QVERIFY(sent.get());
        QCOMPARE(pathsSpy.count(), 0);
        const LaunchRequest received =
            qvariant_cast<LaunchRequest>(requestSpy.takeFirst().at(0));
        QVERIFY(received.quit);
        QVERIFY(!received.browse);
        QVERIFY(received.paths.isEmpty());
    }

    void v3ProtocolFrameStillAcceptedWithDefaultQuitFalse() {
        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY(primary.tryBecomePrimary());
        QSignalSpy requestSpy(&primary, &SingleInstanceGuard::requestReceived);

        QLocalSocket sender;
        sender.connectToServer(primary.serverName());
        QVERIFY(sender.waitForConnected(2000));
        QByteArray blob;
        {
            QDataStream out(&blob, QIODevice::WriteOnly);
            out.setVersion(QDataStream::Qt_6_0);
            out << quint32(0x4A505333)   // kProtocolMagicV3("JPS3")
                << QStringList{QStringLiteral("C:/v3/dir")}
                << QStringLiteral("name")
                << false << false << false << true;
        }
        QCOMPARE(sender.write(blob), blob.size());
        sender.flush();
        QTRY_COMPARE(requestSpy.count(), 1);
        const LaunchRequest received =
            qvariant_cast<LaunchRequest>(requestSpy.takeFirst().at(0));
        QCOMPARE(received.paths, QStringList{QStringLiteral("C:/v3/dir")});
        QVERIFY(received.browse);
        QVERIFY(!received.quit);
    }

    void longTempDirAvoidsDirectoryCollision() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString longSubdir = QStringLiteral(
            "long_ipc_probe_directory_exceeding_unix_domain_socket_path_limit_96_bytes_pad_0123456789/tmp");
        QVERIFY(QDir(root.path()).mkpath(longSubdir));
        const QString longTemp = QDir(root.path()).filePath(longSubdir);

        const auto saveEnv = [](const char* name) {
            return qMakePair(qEnvironmentVariableIsSet(name), qEnvironmentVariable(name));
        };
        const auto restoreEnv = [](const char* name, const QPair<bool, QString>& prev) {
            if (prev.first) qputenv(name, prev.second.toUtf8());
            else qunsetenv(name);
        };
        const auto prevTmpDir = saveEnv("TMPDIR");
        const auto prevTmp = saveEnv("TMP");
        const auto prevTemp = saveEnv("TEMP");
        const auto prevXdg = saveEnv("XDG_RUNTIME_DIR");
        const auto guardEnv = qScopeGuard([&] {
            restoreEnv("TMPDIR", prevTmpDir);
            restoreEnv("TMP", prevTmp);
            restoreEnv("TEMP", prevTemp);
            restoreEnv("XDG_RUNTIME_DIR", prevXdg);
        });

        const QByteArray nativeTemp = QDir::toNativeSeparators(longTemp).toUtf8();
        qputenv("TMPDIR", nativeTemp);
        qputenv("TMP", nativeTemp);
        qputenv("TEMP", nativeTemp);
        qunsetenv("XDG_RUNTIME_DIR");

        const QString key = freshKey() + QStringLiteral("-JanusProbeUser");
        SingleInstanceGuard primary(key);
        QVERIFY2(primary.tryBecomePrimary(), qPrintable(primary.lastError()));
        QVERIFY(primary.isPrimary());
        QVERIFY(!QFileInfo(primary.serverName()).isDir());

        QSignalSpy requestSpy(&primary, &SingleInstanceGuard::requestReceived);
        SingleInstanceGuard second(key);
        QVERIFY(!second.tryBecomePrimary());
        LaunchRequest req;
        req.quit = true;
        auto sent = std::async(std::launch::async, [&second, req] {
            return second.sendRequestToPrimary(req);
        });
        QTRY_COMPARE(requestSpy.count(), 1);
        QVERIFY(sent.get());
        QVERIFY(qvariant_cast<LaunchRequest>(requestSpy.takeFirst().at(0)).quit);
    }

#ifdef Q_OS_LINUX
    void xdgRuntimeDirAndActivationTokenRoundTrip() {
        QTemporaryDir rtDir;
        QVERIFY(rtDir.isValid());
        const bool hadXdg = qEnvironmentVariableIsSet("XDG_RUNTIME_DIR");
        const QByteArray prevXdg = qgetenv("XDG_RUNTIME_DIR");
        const auto restoreXdg = qScopeGuard([&] {
            if (!hadXdg) qunsetenv("XDG_RUNTIME_DIR");
            else qputenv("XDG_RUNTIME_DIR", prevXdg);
        });
        qputenv("XDG_RUNTIME_DIR", rtDir.path().toUtf8());

        const QString key = freshKey();
        SingleInstanceGuard primary(key);
        QVERIFY2(primary.tryBecomePrimary(), qPrintable(primary.lastError()));
        QVERIFY(primary.serverName().startsWith(rtDir.path()));

        QSignalSpy requestSpy(&primary, &SingleInstanceGuard::requestReceived);
        SingleInstanceGuard second(key);
        QVERIFY(!second.tryBecomePrimary());

        LaunchRequest req;
        req.paths = {QStringLiteral("/tmp/test-image.png")};
        req.activationToken = QStringLiteral("wayland-act-token-42");
        auto sent = std::async(std::launch::async, [&second, req] {
            return second.sendRequestToPrimary(req);
        });
        QTRY_COMPARE(requestSpy.count(), 1);
        QVERIFY(sent.get());
        const LaunchRequest received =
            qvariant_cast<LaunchRequest>(requestSpy.takeFirst().at(0));
        QCOMPARE(received.paths, req.paths);
        QCOMPARE(received.activationToken, QStringLiteral("wayland-act-token-42"));
    }
#endif
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(SingleInstanceGuard, SingleInstanceGuardTest)
#include "SingleInstanceGuardTest.moc"
