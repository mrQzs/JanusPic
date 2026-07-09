#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

// 高位深用例直接实例化 OpenCvImageSource(私有类,测试编入源文件),
// 样张用 cv::imwrite 直写:既锁定 Mat 类型/值域,又保证不被 QImageReader 抢先。
#if JANUS_HAS_OPENCV
#include "OpenCvImageSource.h"
#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <limits>
#endif

using namespace janus;

namespace {
QString makeImage(const QDir& dir, const QString& name, const char* format) {
    QImage image(96, 64, QImage::Format_RGB32);
    image.fill(QColor(48, 96, 160));
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, format)) {
        qFatal("failed to write test image: %s", qPrintable(path));
    }
    return path;
}

#if JANUS_HAS_OPENCV
QString writeMat(const QDir& dir, const QString& name, const cv::Mat& mat) {
    const QString path = dir.absoluteFilePath(name);
    if (!cv::imwrite(path.toStdString(), mat)) {
        qFatal("failed to write test mat: %s", qPrintable(path));
    }
    return path;
}

QImage openViaOpenCv(const QString& path) {
    core::OpenCvImageSource src;
    auto stream = src.open(path);
    return stream ? stream->readFrame(0) : QImage();
}

// 手拼最小 8-bit 灰度+alpha TIFF(cv::imwrite 不收 2 通道 Mat,构造不出
// 这类样张):II 小端头 + 单 strip 无压缩数据 + 10 项 IFD。
QString writeGrayAlphaTiff(const QDir& dir, const QString& name,
                           quint8 gray, quint8 alpha, int size = 8) {
    QByteArray bytes;
    auto put16 = [&bytes](quint16 v) { bytes.append(char(v & 0xFF)); bytes.append(char(v >> 8)); };
    auto put32 = [&bytes](quint32 v) {
        for (int i = 0; i < 4; ++i) bytes.append(char((v >> (8 * i)) & 0xFF));
    };
    const quint32 dataBytes = quint32(size * size * 2);
    bytes.append("II"); put16(42); put32(8 + dataBytes);          // IFD 紧随像素数据
    for (int i = 0; i < size * size; ++i) { bytes.append(char(gray)); bytes.append(char(alpha)); }
    auto entry = [&](quint16 tag, quint16 type, quint32 count, quint32 value) {
        put16(tag); put16(type); put32(count); put32(value);
    };
    put16(10);                                                    // entry 数
    entry(256, 3, 1, quint32(size));                              // ImageWidth
    entry(257, 3, 1, quint32(size));                              // ImageLength
    entry(258, 3, 2, 8 | (8u << 16));                             // BitsPerSample [8,8] 内联
    entry(259, 3, 1, 1);                                          // Compression: none
    entry(262, 3, 1, 1);                                          // Photometric: BlackIsZero
    entry(273, 4, 1, 8);                                          // StripOffsets
    entry(277, 3, 1, 2);                                          // SamplesPerPixel
    entry(278, 3, 1, quint32(size));                              // RowsPerStrip
    entry(279, 4, 1, dataBytes);                                  // StripByteCounts
    entry(338, 3, 1, 2);                                          // ExtraSamples: unassociated
    put32(0);                                                     // 无下一 IFD
    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size()) {
        qFatal("failed to write gray+alpha tiff: %s", qPrintable(path));
    }
    return path;
}
#endif
}  // namespace

class OpenCvImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void registersOpenCvSource();
    void decodesPngAndJpeg();
    void decodesByMagicWhenExtensionIsUnknown();
    void preserves16BitColorTiff();
    void preserves16BitAlphaTiff();
    void mapsUnitRangeFloatTiff();
    void normalizesArbitraryRangeFloatTiff();
    void keepsChannelOrderForFloatColorTiff();
    void clampsNonFiniteFloatTiff();
    void decodesGrayAlphaTiff();
    void inputBytesLimitRejectsHugeFile();     // R1/T4.2:readAll 前字节上限
    void envPixelLimitRejectsOversizedDecode(); // R1/T4.2:官方像素上限实测(置于最后:改进程 env)
};

void OpenCvImageSourceTest::registersOpenCvSource() {
#if JANUS_HAS_OPENCV
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OpenCvSource"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    // R1/T4.2 门禁执行:OPENCV_IO_MAX_IMAGE_PIXELS 实测不生效(见下方
    // 事实哨兵)→ imdecode 无分配前保护 → 兜底源不注册(设计门二轮裁定,
    // 根治在 T6 WIC)。本断言钉「不注册」不回潜;类本身保留编译可直构。
    const QStringList names = ctx.imageSources()->sourceNames();
    QVERIFY(names.contains(QStringLiteral("QtImageSource")));
    QVERIFY(!names.contains(QStringLiteral("OpenCvImageSource")));
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控),注册点被 #if 掉");
#endif
}

void OpenCvImageSourceTest::decodesPngAndJpeg() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString png = makeImage(dir, QStringLiteral("from-opencv.png"), "PNG");
    const QString jpg = makeImage(dir, QStringLiteral("from-opencv.jpg"), "JPG");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OpenCvDecode"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto pngStream = ctx.imageSources()->open(png);
    QVERIFY(pngStream);
    QCOMPARE(pngStream->size(), QSize(96, 64));

    auto jpgStream = ctx.imageSources()->open(jpg);
    QVERIFY(jpgStream);
    QCOMPARE(jpgStream->size(), QSize(96, 64));
}

// R1/T4.2 语义更新:OpenCV 兜底禁用注册后,错后缀图由 QtImageSource 魔数
// 嗅探接住(canHandle 增补)——用户可见行为不变(仍打得开),承担者迁移。
void OpenCvImageSourceTest::decodesByMagicWhenExtensionIsUnknown() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = makeImage(dir, QStringLiteral("from-opencv.unknown"), "PNG");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("OpenCvMagic"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto stream = ctx.imageSources()->open(path);
    QVERIFY(stream);
    QCOMPARE(stream->size(), QSize(96, 64));
}

// 16-bit 彩色 TIFF(CV_16UC3):直通 Format_RGBX64,分量不掉精度。
// 修复前 default 分支 convertTo(CV_8U) 无缩放,0..65535 按 1:1 截断到 255(全白)。
void OpenCvImageSourceTest::preserves16BitColorTiff() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const cv::Mat mat(8, 8, CV_16UC3, cv::Scalar(10000, 30000, 60000));  // BGR
    const QString path = writeMat(QDir(tmp.path()), QStringLiteral("color16.tiff"), mat);

    const QImage img = openViaOpenCv(path);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(8, 8));
    QCOMPARE(img.format(), QImage::Format_RGBX64);
    const QRgba64 px = img.pixelColor(4, 4).rgba64();
    QCOMPARE(int(px.red()),   60000);
    QCOMPARE(int(px.green()), 30000);
    QCOMPARE(int(px.blue()),  10000);
    // RGBX64 语义要求第 4 分量恒 65535,而 pixelColor 对该格式无条件报
    // 65535,须看原始内存才能锁定 cvtColor「16U 补满量程 alpha」的行为。
    const quint16* raw = reinterpret_cast<const quint16*>(img.constScanLine(4)) + 4 * 4;
    QCOMPARE(int(raw[3]), 65535);
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

// 16-bit RGBA TIFF(CV_16UC4):直通 Format_RGBA64,alpha 同样保留 16-bit。
void OpenCvImageSourceTest::preserves16BitAlphaTiff() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const cv::Mat mat(8, 8, CV_16UC4, cv::Scalar(10000, 30000, 60000, 40000));  // BGRA
    const QString path = writeMat(QDir(tmp.path()), QStringLiteral("alpha16.tiff"), mat);

    const QImage img = openViaOpenCv(path);
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGBA64);
    const QRgba64 px = img.pixelColor(4, 4).rgba64();
    QCOMPARE(int(px.red()),   60000);
    QCOMPARE(int(px.green()), 30000);
    QCOMPARE(int(px.blue()),  10000);
    QCOMPARE(int(px.alpha()), 40000);
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

// 32-bit float TIFF、值域 0..1(常见约定):按绝对亮度映射(×255),
// 不做 min/max 拉伸。修复前 convertTo 截断后 0.25→0、0.75→1,近乎全黑。
void OpenCvImageSourceTest::mapsUnitRangeFloatTiff() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    cv::Mat mat(8, 8, CV_32FC1, cv::Scalar(0.25));
    mat(cv::Rect(4, 0, 4, 8)).setTo(0.75);
    const QString path = writeMat(QDir(tmp.path()), QStringLiteral("unit-f32.tiff"), mat);

    const QImage img = openViaOpenCv(path);
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_Grayscale8);
    const int left  = img.pixelColor(1, 1).red();
    const int right = img.pixelColor(6, 6).red();
    QVERIFY2(qAbs(left - 64) <= 1,  qPrintable(QStringLiteral("left=%1 期望≈64").arg(left)));
    QVERIFY2(qAbs(right - 191) <= 1, qPrintable(QStringLiteral("right=%1 期望≈191").arg(right)));
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

// 32-bit float TIFF、任意值域(科研数据,不可假设 0..1):min/max 归一化后可视。
void OpenCvImageSourceTest::normalizesArbitraryRangeFloatTiff() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    cv::Mat mat(8, 8, CV_32FC1, cv::Scalar(-50.0));
    mat(cv::Rect(3, 0, 3, 8)).setTo(50.0);
    mat(cv::Rect(6, 0, 2, 8)).setTo(150.0);
    const QString path = writeMat(QDir(tmp.path()), QStringLiteral("sci-f32.tiff"), mat);

    const QImage img = openViaOpenCv(path);
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_Grayscale8);
    const int low  = img.pixelColor(1, 1).red();
    const int mid  = img.pixelColor(4, 4).red();
    const int high = img.pixelColor(7, 7).red();
    QCOMPARE(low, 0);
    QVERIFY2(qAbs(mid - 128) <= 1, qPrintable(QStringLiteral("mid=%1 期望≈128").arg(mid)));
    QCOMPARE(high, 255);
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

// 32-bit float 彩色 TIFF(CV_32FC3,0..1):归一化后 BGR→RGB 通道次序不乱。
void OpenCvImageSourceTest::keepsChannelOrderForFloatColorTiff() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const cv::Mat mat(8, 8, CV_32FC3, cv::Scalar(0.2, 0.4, 0.8));  // BGR
    const QString path = writeMat(QDir(tmp.path()), QStringLiteral("color-f32.tiff"), mat);

    const QImage img = openViaOpenCv(path);
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGB888);
    const QColor px = img.pixelColor(4, 4);
    QVERIFY2(qAbs(px.red() - 204) <= 1,  qPrintable(QStringLiteral("r=%1 期望≈204").arg(px.red())));
    QVERIFY2(qAbs(px.green() - 102) <= 1, qPrintable(QStringLiteral("g=%1 期望≈102").arg(px.green())));
    QVERIFY2(qAbs(px.blue() - 51) <= 1,  qPrintable(QStringLiteral("b=%1 期望≈51").arg(px.blue())));
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

// 含 NaN/±Inf 的 32F(科研 nodata 惯例):仅有限值参与值域统计,非有限
// 像素夹到值域端点(NaN/-Inf→暗端,+Inf→亮端)。修复前一个 Inf 即把
// alpha 拉成 0,整图糊死;convertTo 对非有限值的饱和方向是实现细节
// (x86 向量转换可把 +Inf 产出 INT_MIN 变黑),故须显式夹紧。
void OpenCvImageSourceTest::clampsNonFiniteFloatTiff() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    cv::Mat mat(8, 8, CV_32FC1, cv::Scalar(0.25));
    mat(cv::Rect(4, 0, 4, 8)).setTo(0.75);
    mat.at<float>(0, 0) = std::numeric_limits<float>::quiet_NaN();
    mat.at<float>(1, 1) = -std::numeric_limits<float>::infinity();
    mat.at<float>(2, 2) = std::numeric_limits<float>::infinity();
    const QString path = writeMat(QDir(tmp.path()), QStringLiteral("nodata-f32.tiff"), mat);

    const QImage img = openViaOpenCv(path);
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_Grayscale8);
    const int fin  = img.pixelColor(1, 0).red();   // 有限 0.25 → ≈64(绝对映射不受污染)
    const int nan  = img.pixelColor(0, 0).red();   // NaN  → 夹到 0.25 → ≈64
    const int ninf = img.pixelColor(1, 1).red();   // -Inf → 夹到 0.25 → ≈64
    const int pinf = img.pixelColor(2, 2).red();   // +Inf → 夹到 0.75 → ≈191
    QVERIFY2(qAbs(fin - 64) <= 1,  qPrintable(QStringLiteral("finite=%1 期望≈64").arg(fin)));
    QVERIFY2(qAbs(nan - 64) <= 1,  qPrintable(QStringLiteral("nan=%1 期望≈64").arg(nan)));
    QVERIFY2(qAbs(ninf - 64) <= 1, qPrintable(QStringLiteral("-inf=%1 期望≈64").arg(ninf)));
    QVERIFY2(qAbs(pinf - 191) <= 1, qPrintable(QStringLiteral("+inf=%1 期望≈191").arg(pinf)));
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

// 灰度+alpha TIFF(SamplesPerPixel=2)不得静默打不开。实测当前打包的
// OpenCV imdecode 在解码层即把 GA 简并为单通道灰度(alpha 丢弃),走
// 8UC1 直通;matToImage 的 2 通道分支为防御路径(未来版本/其他容器若
// 产出 CV_xxC2 则灰铺 RGB、第二通道作 alpha)。cv::imwrite 不收 2 通道
// Mat、imdecode 不产出 C2,故本用例并不覆盖该防御分支,只锁定「能打开
// + 灰度正确」的用户可感知契约。
void OpenCvImageSourceTest::decodesGrayAlphaTiff() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = writeGrayAlphaTiff(QDir(tmp.path()),
                                            QStringLiteral("gray-alpha.tiff"), 96, 192);

    const QImage img = openViaOpenCv(path);
    QVERIFY(!img.isNull());
    QCOMPARE(img.size(), QSize(8, 8));
    const QColor px = img.pixelColor(4, 4);
    QCOMPARE(px.red(),   96);
    QCOMPARE(px.green(), 96);
    QCOMPARE(px.blue(),  96);
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

// R1/T4.2:输入字节上限在 readAll 之前拦截——像素上限管不住编码文件本身
// 过大(readAll 即分配文件级内存)。ForTest 缩到 1KB 直测拒绝路径。
void OpenCvImageSourceTest::inputBytesLimitRejectsHugeFile() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = makeImage(QDir(tmp.path()), QStringLiteral("in.png"), "PNG");
    const qint64 size = QFileInfo(path).size();
    QVERIFY(size > 1);

    core::OpenCvImageSource src;
    core::OpenCvImageSource::setMaxInputBytesForTest(size - 1);   // 阈值自适应,恰好超限
    QVERIFY2(!src.open(path), "超过输入字节上限应拒绝(readAll 前)");
    core::OpenCvImageSource::setMaxInputBytesForTest(512LL * 1024 * 1024);
    QVERIFY(src.open(path) != nullptr);
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

// R1/T4.2 事实哨兵:本 OpenCV 4.12 构建不尊重 OPENCV_IO_MAX_IMAGE_PIXELS
//(qputenv 与进程启动前置 env 双路实测均不拦截)——这正是兜底源被禁用
// 注册的依据。**本用例若变红 = 构建/升级后开始拦截**,届时可评估恢复
// CoreContext 注册(见 CoreContext.cpp 门禁注释)。置于最后:改进程 env。
void OpenCvImageSourceTest::envPixelLimitRejectsOversizedDecode() {
#if JANUS_HAS_OPENCV
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = makeImage(QDir(tmp.path()), QStringLiteral("px.png"), "PNG");   // 96×64=6144px
    qputenv("OPENCV_IO_MAX_IMAGE_PIXELS", "1000");   // 上限 1000px < 6144px
    core::OpenCvImageSource src;
    const bool stillDecodes = (src.open(path) != nullptr);
    qunsetenv("OPENCV_IO_MAX_IMAGE_PIXELS");
    QVERIFY2(stillDecodes,
             "变量开始生效了:像素上限机制可用,可评估恢复兜底源注册(撤销门禁)");
#else
    QSKIP("Debug 配置无 OpenCV(janus::opencv 门控)");
#endif
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    OpenCvImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "OpenCvImageSourceTest.moc"
