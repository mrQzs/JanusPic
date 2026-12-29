// F27 片3:进程级视频缩略图队列(设计 §2-T5/T7)。真 tiny.mp4 走 shell
// 提帧(环境门同片1);失败分类/冷却/代际全离线可控。
#include "VideoThumbQueue.h"

#include "janus/core/VideoThumbnailer.h"

#include <QtTest>
#include <QCoreApplication>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>

using janus::ui::VideoThumbQueue;

namespace {
QString fixture(const QString& name) {
    return QStringLiteral(JANUS_TEST_FIXTURES) + QLatin1Char('/') + name;
}
bool shellUsable() {   // 落库 gate.jpg(片1复核低2:不依赖 Qt JPEG 编码器)
#ifdef Q_OS_WIN
    return janus::core::VideoThumbnailer::extract(
               fixture(QStringLiteral("gate.jpg")), 64)
        .thumbnailOk;
#else
    return janus::core::VideoThumbnailer::extract(
               fixture(QStringLiteral("tiny.mp4")), 64)
        .thumbnailOk;
#endif
}
}  // namespace

class VideoThumbQueueTest : public QObject {
    Q_OBJECT
private slots:
    void init() {
        // 单例跨用例:每用例前复位代际/负缓存/冷却(设计:invalidate=源切换)。
        VideoThumbQueue::instance()->invalidate();
        VideoThumbQueue::instance()->setCooldownForTest(60000);
    }
    void extractsAndCoalescesDuplicateRequests();
    void permanentFailureNegativeCached();
    void transientFailureCoolsDownThenRetryEligible();
    void invalidateClearsFailureState();
};

void VideoThumbQueueTest::extractsAndCoalescesDuplicateRequests() {
    if (!shellUsable()) QSKIP("shell thumbnail pipeline unavailable");
    auto* q = VideoThumbQueue::instance();
    QSignalSpy ready(q, &VideoThumbQueue::thumbReady);
    QSignalSpy meta(q, &VideoThumbQueue::videoMetaReady);
    const QString mp4 = fixture(QStringLiteral("tiny.mp4"));
    q->request(mp4);
    q->request(mp4);   // 在飞去重:两视图同路径天然合并(设计 T5)
    QTRY_VERIFY_WITH_TIMEOUT(ready.count() >= 1, 8000);
    QTest::qWait(150);   // 容第二次(若未去重)回投到达
    QCOMPARE(ready.count(), 1);
    QCOMPARE(ready.at(0).at(0).toString(), mp4);
    QVERIFY(!ready.at(0).at(1).value<QImage>().isNull());
    QCOMPARE(meta.count(), 1);
    const auto m = meta.at(0).at(1).value<janus::core::VideoMeta>();
    QVERIFY(m.durationMs >= 200 && m.durationMs <= 350);
    QCOMPARE(m.dimensions, QSize(128, 96));
}

void VideoThumbQueueTest::permanentFailureNegativeCached() {
    if (!shellUsable()) QSKIP("shell thumbnail pipeline unavailable");
    QTemporaryDir dir;
    auto* q = VideoThumbQueue::instance();
    const QString fake = dir.filePath(QStringLiteral("fake.mp4"));
    {
        QFile f(fake);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("not video");
    }
    QSignalSpy failed(q, &VideoThumbQueue::thumbFailed);
    q->request(fake);
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 8000);
    QCOMPARE(failed.at(0).at(0).toString(), fake);
    QCOMPARE(failed.at(0).at(1).toBool(), true);   // WTS_E_FAILEDEXTRACTION=终态
    q->request(fake);   // 负缓存:不再烧 COM(滚动反复场景,设计 T7)
    QTest::qWait(200);
    QCOMPARE(failed.count(), 1);
}

void VideoThumbQueueTest::transientFailureCoolsDownThenRetryEligible() {
    auto* q = VideoThumbQueue::instance();
    q->setCooldownForTest(120);
    // 不存在的盘符路径:SHCreateItem ERROR_PATH_NOT_FOUND 系 → 暂态(M3:
    // 网络盘暂断同类,不得永久占位)。
    const QString ghost = QStringLiteral("Z:/nope/ghost.mp4");
    QSignalSpy failed(q, &VideoThumbQueue::thumbFailed);
    QSignalSpy retry(q, &VideoThumbQueue::retryEligible);
    q->request(ghost);
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 8000);
    QCOMPARE(failed.at(0).at(1).toBool(), false);   // 暂态
    q->request(ghost);   // 冷却期内:忽略
    QTest::qWait(60);
    QCOMPARE(failed.count(), 1);
    // 冷却到期:队列单定时器主动广播(二审中3,恒可见条目也能恢复)。
    QTRY_COMPARE_WITH_TIMEOUT(retry.count(), 1, 5000);
    QCOMPARE(retry.at(0).at(0).toString(), ghost);
    q->request(ghost);   // 冷却已清:重试真正发起(再收一次暂态失败)
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 2, 8000);
}

void VideoThumbQueueTest::invalidateClearsFailureState() {
    auto* q = VideoThumbQueue::instance();
    q->setCooldownForTest(60000);   // 长冷却:只有 invalidate 能解
    const QString ghost = QStringLiteral("Z:/nope/ghost2.mp4");
    QSignalSpy failed(q, &VideoThumbQueue::thumbFailed);
    q->request(ghost);
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 8000);
    q->request(ghost);
    QTest::qWait(100);
    QCOMPARE(failed.count(), 1);    // 冷却挡住
    q->invalidate();                // 源切换:冷却/负缓存/在飞登记全清
    q->request(ghost);
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 2, 8000);   // 立即可重试
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(VideoThumbQueue) {
    QCoreApplication app(argc, argv);   // 队列无 widget:核心事件循环即可
    VideoThumbQueueTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "VideoThumbQueueTest.moc"
