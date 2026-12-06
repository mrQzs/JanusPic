// F27 片1:Shell 视频缩略图核心(设计 §2-T1/T2/T7)。
// 夹具:tests/fixtures/video/tiny.mp4(片0 自举,8帧 128×96 H.264 @30fps,
// 时长 266ms)。环境门(一审 L2):对临时 jpg 做 THUMBNAILONLY 提取——
// jpg 处理器系统必有,jpg 失败=环境缺 shell 能力才 QSKIP;jpg 成功而
// mp4 失败=真回归必红。
#include "janus/core/VideoThumbnailer.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

using janus::core::VideoThumbnailer;
using janus::core::VideoThumbnail;

namespace {
QString fixture(const QString& name) {
    return QStringLiteral(JANUS_TEST_FIXTURES) + QLatin1Char('/') + name;
}

// 片1复核低2:环境门用**落库好 jpg**(GDI+ 生成,fixtures/video/gate.jpg)
// ——现生成依赖 Qt JPEG 编码插件,无 qjpeg 构建会把三个集成测试全 QSKIP
// 而产品实际经 WIC/Shell 完全可用。
bool shellThumbEnvironmentUsable() {
    return VideoThumbnailer::extract(fixture(QStringLiteral("gate.jpg")), 128)
        .thumbnailOk;
}
}  // namespace

class VideoThumbnailerTest : public QObject {
    Q_OBJECT
private slots:
    void resolutionLabels();
    void durationFormatting();
    void permanentFailureClassification();
    void extensionCatalog();
    void staRetryMergeMatrix();
    void dibAlphaNormalization();
#ifdef Q_OS_WIN
    void extractsRepresentativeFrameAndMetadata();
    void fakeVideoFailsPermanently();
    void missingFileFailsGracefully();
#endif
#ifdef Q_OS_MACOS
    void extractsRepresentativeFrameAndMetadataMac();
    void fakeVideoFailsGracefullyMac();
    void missingFileFailsGracefullyMac();
#endif
#ifdef Q_OS_LINUX
    void extractsRepresentativeFrameAndMetadataLinux();
    void fakeVideoFailsCleanlyWithoutTempLeaksLinux();
    void missingFileFailsGracefullyLinux();
#endif
};

void VideoThumbnailerTest::resolutionLabels() {
    QCOMPARE(VideoThumbnailer::resolutionLabel({3840, 2160}), QStringLiteral("4K"));
    QCOMPARE(VideoThumbnailer::resolutionLabel({2560, 1440}), QStringLiteral("1440p"));
    QCOMPARE(VideoThumbnailer::resolutionLabel({1920, 1080}), QStringLiteral("1080p"));
    QCOMPARE(VideoThumbnailer::resolutionLabel({1280, 720}),  QStringLiteral("720p"));
    QCOMPARE(VideoThumbnailer::resolutionLabel({640, 480}),   QStringLiteral("480p"));
    // 竖视频按长边判档(1080×1920 = 1080p 素材竖拍)。
    QCOMPARE(VideoThumbnailer::resolutionLabel({1080, 1920}), QStringLiteral("1080p"));
    QCOMPARE(VideoThumbnailer::resolutionLabel({128, 96}),    QStringLiteral("96p"));
    QCOMPARE(VideoThumbnailer::resolutionLabel(QSize()),      QString());
}

void VideoThumbnailerTest::durationFormatting() {
    QCOMPARE(VideoThumbnailer::formatDuration(0),        QStringLiteral("0:00"));
    QCOMPARE(VideoThumbnailer::formatDuration(266),      QStringLiteral("0:00"));
    QCOMPARE(VideoThumbnailer::formatDuration(59999),    QStringLiteral("0:59"));
    QCOMPARE(VideoThumbnailer::formatDuration(74000),    QStringLiteral("1:14"));
    QCOMPARE(VideoThumbnailer::formatDuration(3600000),  QStringLiteral("1:00:00"));
    QCOMPARE(VideoThumbnailer::formatDuration(3661000),  QStringLiteral("1:01:01"));
    QCOMPARE(VideoThumbnailer::formatDuration(-1),       QString());   // 未知不显
}

void VideoThumbnailerTest::permanentFailureClassification() {
    // 终态(§2-T7):无处理器/不支持——0x8004B200 为 fake.mp4 实测值。
    QVERIFY(VideoThumbnailer::isPermanentFailure(long(0x8004B200)));   // WTS_E_FAILEDEXTRACTION
    QVERIFY(VideoThumbnailer::isPermanentFailure(long(0x80004001)));   // E_NOTIMPL
    QVERIFY(VideoThumbnailer::isPermanentFailure(long(0x80070032)));   // ERROR_NOT_SUPPORTED
    // 暂态:IO/泛化失败冷却重试。
    QVERIFY(!VideoThumbnailer::isPermanentFailure(long(0x80004005))); // E_FAIL
    QVERIFY(!VideoThumbnailer::isPermanentFailure(long(0x8007001F))); // ERROR_GEN_FAILURE
    QVERIFY(!VideoThumbnailer::isPermanentFailure(0));                // 成功≠终态失败
    // 片1复核中1 回归:提取超时=暂态资源故障,误判终态会让偶发超时永久占位。
    QVERIFY(!VideoThumbnailer::isPermanentFailure(long(0x8004B201))); // WTS_E_EXTRACTIONTIMEDOUT
}

void VideoThumbnailerTest::staRetryMergeMatrix() {
    // 片1复核中2 回归:STA 重试分量合并四组合(裸覆盖会丢首轮 meta;两侧
    // 均无帧须置 staExhausted 交队列终态化)。
    auto mk = [](bool thumb, bool meta, long hr) {
        VideoThumbnail t;
        t.thumbnailOk = thumb;
        if (thumb) {
            t.frame = QImage(4, 4, QImage::Format_ARGB32);
            t.frame.fill(Qt::red);
        }
        t.meta.valid = meta;
        if (meta) t.meta.durationMs = 500;
        t.hresult = hr;
        return t;
    };
    // ① retry 全成:帧/元数据全采 retry。
    auto r1 = VideoThumbnailer::mergeStaRetry(mk(false, false, 0x80004002),
                                              mk(true, true, 0));
    QVERIFY(r1.thumbnailOk && r1.meta.valid && !r1.staExhausted);
    // ② retry 帧成、meta 败,首轮 meta 成:帧取 retry,meta 保首轮(不丢)。
    auto r2 = VideoThumbnailer::mergeStaRetry(mk(false, true, 0x80004002),
                                              mk(true, false, 0));
    QVERIFY(r2.thumbnailOk);
    QVERIFY(r2.meta.valid);
    QCOMPARE(r2.meta.durationMs, qint64(500));
    // ③ retry 帧败、meta 成:staExhausted 置位 + meta 补入。
    auto r3 = VideoThumbnailer::mergeStaRetry(
        mk(false, false, 0x80004002), mk(false, true, long(0x80004005)));
    QVERIFY(!r3.thumbnailOk && r3.staExhausted && r3.meta.valid);
    // ④ 双败:staExhausted + hresult 取 retry 的。
    auto r4 = VideoThumbnailer::mergeStaRetry(
        mk(false, false, 0x80004002), mk(false, false, long(0x80004005)));
    QVERIFY(!r4.thumbnailOk && r4.staExhausted);
    QCOMPARE(r4.hresult, long(0x80004005));
}

void VideoThumbnailerTest::dibAlphaNormalization() {
    // 片1复核低3 回归:全零 alpha → 置 255(防「非空绘制全透明」假绿);
    // 有效 alpha → 预乘格式。
    QImage zero(3, 3, QImage::Format_ARGB32);
    zero.fill(QColor(10, 20, 30, 0));
    const QImage n = VideoThumbnailer::normalizeDibAlpha(zero);
    QCOMPARE(n.pixelColor(1, 1).alpha(), 255);
    QCOMPARE(n.pixelColor(1, 1).red(), 10);
    QImage part(2, 2, QImage::Format_ARGB32);
    part.setPixelColor(0, 0, QColor(255, 0, 0, 255));
    part.setPixelColor(1, 1, QColor(0, 255, 0, 128));
    const QImage p = VideoThumbnailer::normalizeDibAlpha(part);
    QCOMPARE(p.format(), QImage::Format_ARGB32_Premultiplied);
}

void VideoThumbnailerTest::extensionCatalog() {
    const auto& exts = VideoThumbnailer::videoExtensionsUpper();
    for (const char* e : {"MP4", "MOV", "M4V", "MKV", "AVI", "WEBM", "WMV"})
        QVERIFY2(exts.contains(QLatin1String(e)), e);
    QVERIFY(!exts.contains(QStringLiteral("JPG")));
    QVERIFY(!exts.contains(QStringLiteral("ZIP")));
}

#ifdef Q_OS_WIN

void VideoThumbnailerTest::extractsRepresentativeFrameAndMetadata() {
    if (!shellThumbEnvironmentUsable())
        QSKIP("shell thumbnail pipeline unavailable in this session");
    const VideoThumbnail t = VideoThumbnailer::extract(fixture(QStringLiteral("tiny.mp4")), 256);
    QVERIFY(t.thumbnailOk);
    QVERIFY(!t.frame.isNull());
    // 原始 4:3 宽高比保持(THUMBNAILONLY 真帧;icon fallback 是方图,H1)。
    const double ratio = double(t.frame.width()) / double(t.frame.height());
    QVERIFY2(ratio > 1.15 && ratio < 1.55, qPrintable(QString::number(ratio)));
    // alpha 规范化(一审 M6):不得全透明。
    QCOMPARE(t.frame.pixelColor(t.frame.width() / 2, t.frame.height() / 2).alpha(), 255);
    QVERIFY(t.meta.valid);
    QVERIFY2(t.meta.durationMs >= 200 && t.meta.durationMs <= 350,
             qPrintable(QString::number(t.meta.durationMs)));   // 真值 266ms
    QCOMPARE(t.meta.dimensions, QSize(128, 96));
}

void VideoThumbnailerTest::fakeVideoFailsPermanently() {
    if (!shellThumbEnvironmentUsable())
        QSKIP("shell thumbnail pipeline unavailable in this session");
    QTemporaryDir dir;
    const QString fake = dir.filePath(QStringLiteral("fake.mp4"));
    {
        QFile f(fake);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("this is not a video");
    }
    const VideoThumbnail t = VideoThumbnailer::extract(fake, 256);
    QVERIFY(!t.thumbnailOk);   // icon fallback 被 THUMBNAILONLY 挡住(H1)
    QVERIFY(t.frame.isNull());
    QVERIFY(VideoThumbnailer::isPermanentFailure(t.hresult));   // 0x8004B200
}

void VideoThumbnailerTest::missingFileFailsGracefully() {
    const VideoThumbnail t = VideoThumbnailer::extract(
        QStringLiteral("Z:/no/such/dir/nothing.mp4"), 256);
    QVERIFY(!t.thumbnailOk);
    QVERIFY(!t.meta.valid);
}

#endif   // Q_OS_WIN

#ifdef Q_OS_MACOS
void VideoThumbnailerTest::extractsRepresentativeFrameAndMetadataMac() {
    const VideoThumbnail t = VideoThumbnailer::extract(fixture(QStringLiteral("tiny.mp4")), 256);
    QVERIFY(t.thumbnailOk);
    QVERIFY(!t.frame.isNull());
    const double ratio = double(t.frame.width()) / double(t.frame.height());
    QVERIFY2(ratio > 1.15 && ratio < 1.55, qPrintable(QString::number(ratio)));
    QCOMPARE(t.frame.pixelColor(t.frame.width() / 2, t.frame.height() / 2).alpha(), 255);
    QVERIFY(t.meta.valid);
    QVERIFY2(t.meta.durationMs >= 200 && t.meta.durationMs <= 350,
             qPrintable(QString::number(t.meta.durationMs)));
    QCOMPARE(t.meta.dimensions, QSize(128, 96));
}

void VideoThumbnailerTest::fakeVideoFailsGracefullyMac() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString fake = dir.filePath(QStringLiteral("fake.mp4"));
    {
        QFile f(fake);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("this is not a video");
    }
    const VideoThumbnail t = VideoThumbnailer::extract(fake, 256);
    QVERIFY(!t.thumbnailOk);
    QVERIFY(t.frame.isNull());
}

void VideoThumbnailerTest::missingFileFailsGracefullyMac() {
    const VideoThumbnail t = VideoThumbnailer::extract(
        QStringLiteral("/nonexistent/januspic/nothing.mp4"), 256);
    QVERIFY(!t.thumbnailOk);
    QVERIFY(!t.meta.valid);
}
#endif

#ifdef Q_OS_LINUX
void VideoThumbnailerTest::extractsRepresentativeFrameAndMetadataLinux() {
    const VideoThumbnail t = VideoThumbnailer::extract(fixture(QStringLiteral("tiny.mp4")), 256);
    QVERIFY(t.thumbnailOk);
    QVERIFY(!t.frame.isNull());
    const double ratio = double(t.frame.width()) / double(t.frame.height());
    QVERIFY2(ratio > 1.15 && ratio < 1.55, qPrintable(QString::number(ratio)));
    QCOMPARE(t.frame.pixelColor(t.frame.width() / 2, t.frame.height() / 2).alpha(), 255);
    QVERIFY(t.meta.valid);
    QVERIFY2(t.meta.durationMs >= 200 && t.meta.durationMs <= 350,
             qPrintable(QString::number(t.meta.durationMs)));
    QCOMPARE(t.meta.dimensions, QSize(128, 96));
}

void VideoThumbnailerTest::fakeVideoFailsCleanlyWithoutTempLeaksLinux() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString fake = dir.filePath(QStringLiteral("fake.mp4"));
    {
        QFile f(fake);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("this is not a video");
    }
    const VideoThumbnail t = VideoThumbnailer::extract(fake, 256);
    QVERIFY(!t.thumbnailOk);
    QVERIFY(t.frame.isNull());
    QVERIFY(t.hresult != 0);
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).size(), 1);
}

void VideoThumbnailerTest::missingFileFailsGracefullyLinux() {
    const VideoThumbnail t = VideoThumbnailer::extract(
        QStringLiteral("/nonexistent/januspic/nothing.mp4"), 256);
    QVERIFY(!t.thumbnailOk);
    QVERIFY(!t.meta.valid);
}
#endif

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(VideoThumbnailer) {
    QCoreApplication app(argc, argv);
    VideoThumbnailerTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "VideoThumbnailerTest.moc"
