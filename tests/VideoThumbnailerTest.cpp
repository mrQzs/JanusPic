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

bool shellThumbEnvironmentUsable(const QTemporaryDir& dir) {
    const QString jpg = dir.filePath(QStringLiteral("gate.jpg"));
    QImage img(64, 48, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    if (!img.save(jpg, "JPG")) return false;
    return VideoThumbnailer::extract(jpg, 128).thumbnailOk;
}
}  // namespace

class VideoThumbnailerTest : public QObject {
    Q_OBJECT
private slots:
    void resolutionLabels();
    void durationFormatting();
    void permanentFailureClassification();
    void extensionCatalog();
#ifdef Q_OS_WIN
    void extractsRepresentativeFrameAndMetadata();
    void fakeVideoFailsPermanently();
    void missingFileFailsGracefully();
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
    QTemporaryDir dir;
    if (!shellThumbEnvironmentUsable(dir))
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
    QTemporaryDir dir;
    if (!shellThumbEnvironmentUsable(dir))
        QSKIP("shell thumbnail pipeline unavailable in this session");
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

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    VideoThumbnailerTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "VideoThumbnailerTest.moc"
