// R1/T6.2:WicImageSource 解码核心——直接实例化(绕 registry,
// tOpenCvImageSource 先例)。样张运行期生成:PNG/BMP/JPG/16bit PNG 用
// QImage 落盘,BC1 DDS 手拼(设计前置实证:未压缩掩码 DDS WIC 不认)。
#include "WicImageSource.h"

#include <QtTest>

#include <QFile>
#include <QImage>
#include <QTemporaryDir>

class WicImageSourceTest : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void pngRoundTrip();
    void bmpOpens();
    void jpgOpens();
    void deep16WithAlphaPassthrough();
    void deep16NoAlphaPassthrough();
    void bc1DdsDecodes();
    void scaledKeepsAspectRatio();
    void scaledNeverUpscales();
    void scaledEmptyTargetEqualsReadFrame();
    void pixelCapRejectsBeforeDecode();
    void openDoesNotRetainFileHandle();
    void canHandleMagicSniffing();
    void supportedExtensionsScope();

private:
    QString writePng(const QSize& size, QImage::Format fmt = QImage::Format_ARGB32);
    QString writeBc1Dds();

    QTemporaryDir m_dir;
    janus::core::WicImageSource m_source;
};

void WicImageSourceTest::init() { QVERIFY(m_dir.isValid()); }

void WicImageSourceTest::cleanup() {
    janus::core::WicImageSource::setMaxPixelsForTest(-1);   // 恢复默认
}

QString WicImageSourceTest::writePng(const QSize& size, QImage::Format fmt) {
    QImage img(size, fmt);
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x)
            img.setPixelColor(x, y,
                              QColor(x * 255 / qMax(1, img.width() - 1),
                                     y * 255 / qMax(1, img.height() - 1), 128));
    static int seq = 0;
    const QString path = m_dir.filePath(QStringLiteral("gen-%1.png").arg(++seq));
    if (!img.save(path, "png")) return {};
    return path;
}

QString WicImageSourceTest::writeBc1Dds() {
    // 8×8 BC1(DXT1)纯色 (R=200,G=100,B=50):设计前置实证的 160 字节样张。
    // DDS_HEADER: CAPS|HEIGHT|WIDTH|PIXELFORMAT|LINEARSIZE, FourCC=DXT1。
    QByteArray dds;
    QDataStream s(&dds, QIODevice::WriteOnly);
    s.setByteOrder(QDataStream::LittleEndian);
    s.writeRawData("DDS ", 4);
    const quint32 kFlags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000;
    // linearSize = 块数×8(8×8 BC1 是 2×2 块 =32;T6.2 复核低级项修正)。
    s << quint32(124) << kFlags << quint32(8) << quint32(8)
      << quint32(2 * 2 * 8) << quint32(0) << quint32(0);
    for (int i = 0; i < 11; ++i) s << quint32(0);            // reserved1
    s << quint32(32) << quint32(0x4);                        // ddspf: FOURCC
    s.writeRawData("DXT1", 4);
    s << quint32(0) << quint32(0) << quint32(0) << quint32(0) << quint32(0);
    s << quint32(0x1000) << quint32(0) << quint32(0) << quint32(0) << quint32(0);
    // BC1 块:color0=color1=RGB565(200,100,50)≈(25,25,6),索引全 0 → 4 块。
    const quint16 c565 = quint16((25 << 11) | (25 << 5) | 6);
    for (int b = 0; b < 4; ++b) s << c565 << c565 << quint32(0);
    const QString path = m_dir.filePath(QStringLiteral("gen.dds"));
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(dds) != dds.size()) return {};
    return path;
}

void WicImageSourceTest::pngRoundTrip() {
    const QString path = writePng({16, 12});
    QVERIFY(!path.isEmpty());
    auto stream = m_source.open(path);
    QVERIFY(stream);
    QCOMPARE(stream->size(), QSize(16, 12));
    QCOMPARE(stream->frameCount(), 1);
    const QImage got = stream->readFrame(0);
    QCOMPARE(got.size(), QSize(16, 12));
    const QImage want = QImage(path).convertToFormat(got.format());
    QCOMPARE(got, want);
}

void WicImageSourceTest::bmpOpens() {
    QImage img(9, 7, QImage::Format_RGB32);
    img.fill(QColor(10, 200, 30));
    const QString path = m_dir.filePath(QStringLiteral("gen.bmp"));
    QVERIFY(img.save(path, "bmp"));
    auto stream = m_source.open(path);
    QVERIFY(stream);
    const QImage got = stream->readFrame(0);
    QCOMPARE(got.size(), QSize(9, 7));
    QCOMPARE(got.pixelColor(4, 3), QColor(10, 200, 30));
}

void WicImageSourceTest::jpgOpens() {
    QImage img(20, 10, QImage::Format_RGB32);
    img.fill(QColor(200, 100, 50));
    const QString path = m_dir.filePath(QStringLiteral("gen.jpg"));
    QVERIFY(img.save(path, "jpg", 95));
    auto stream = m_source.open(path);
    QVERIFY(stream);
    const QImage got = stream->readFrame(0);
    QCOMPARE(got.size(), QSize(20, 10));
    const QColor c = got.pixelColor(10, 5);   // 有损:近似比对
    QVERIFY(qAbs(c.red() - 200) <= 8 && qAbs(c.green() - 100) <= 8 &&
            qAbs(c.blue() - 50) <= 8);
}

void WicImageSourceTest::deep16WithAlphaPassthrough() {
    // 16bit RGBA PNG → WIC 64bppRGBA → Format_RGBA64(高位深直通,A1 惯例)。
    QImage img(6, 5, QImage::Format_RGBA64);
    img.fill(QColor::fromRgba64(qRgba64(0x8000, 0x4000, 0xC000, 0xA000)));
    const QString path = m_dir.filePath(QStringLiteral("gen16a.png"));
    QVERIFY(img.save(path, "png"));
    auto stream = m_source.open(path);
    QVERIFY(stream);
    const QImage got = stream->readFrame(0);
    QCOMPARE(got.format(), QImage::Format_RGBA64);
    const QRgba64 px = got.pixelColor(3, 2).rgba64();
    QVERIFY(qAbs(int(px.red()) - 0x8000) <= 257);
    QVERIFY(qAbs(int(px.alpha()) - 0xA000) <= 257);
}

void WicImageSourceTest::deep16NoAlphaPassthrough() {
    // 16bit RGB(无 alpha)PNG → WIC 48bppRGB → Format_RGBX64,X=65535。
    QImage img(6, 5, QImage::Format_RGBX64);
    img.fill(QColor::fromRgba64(qRgba64(0x1234, 0xFFFF, 0x0000, 0xFFFF)));
    const QString path = m_dir.filePath(QStringLiteral("gen16x.png"));
    QVERIFY(img.save(path, "png"));
    auto stream = m_source.open(path);
    QVERIFY(stream);
    const QImage got = stream->readFrame(0);
    QCOMPARE(got.format(), QImage::Format_RGBX64);
    const QRgba64 px = got.pixelColor(3, 2).rgba64();
    QVERIFY(qAbs(int(px.red()) - 0x1234) <= 257);
    QCOMPARE(px.alpha(), quint16(0xFFFF));
}

void WicImageSourceTest::bc1DdsDecodes() {
    const QString path = writeBc1Dds();
    QVERIFY(!path.isEmpty());
    auto stream = m_source.open(path);
    QVERIFY2(stream, "WIC DDS codec 应认 BC1 压缩样张(前置实证)");
    QCOMPARE(stream->size(), QSize(8, 8));
    const QImage got = stream->readFrame(0);
    QCOMPARE(got.size(), QSize(8, 8));
    const QColor c = got.pixelColor(4, 4);
    // BC1 RGB565 量化:±8 容差。
    QVERIFY2(qAbs(c.red() - 200) <= 8 && qAbs(c.green() - 100) <= 8 &&
                 qAbs(c.blue() - 50) <= 8,
             qPrintable(c.name()));
}

void WicImageSourceTest::scaledKeepsAspectRatio() {
    // 三分支契约(设计 §2.2):缩小先保比例 bounding,400×200→{100,100}
    // 必须出 100×50——直接喂 Scaler 会拉成 100×100。
    const QString path = writePng({400, 200});
    auto stream = m_source.open(path);
    QVERIFY(stream);
    const QImage got = stream->readFrameScaled(0, QSize(100, 100));
    QCOMPARE(got.size(), QSize(100, 50));
}

void WicImageSourceTest::scaledNeverUpscales() {
    const QString path = writePng({400, 200});
    auto stream = m_source.open(path);
    QVERIFY(stream);
    const QImage got = stream->readFrameScaled(0, QSize(800, 800));
    QCOMPARE(got.size(), QSize(400, 200));
}

void WicImageSourceTest::scaledEmptyTargetEqualsReadFrame() {
    const QString path = writePng({40, 20});
    auto stream = m_source.open(path);
    QVERIFY(stream);
    QCOMPARE(stream->readFrameScaled(0, QSize()), stream->readFrame(0));
}

void WicImageSourceTest::pixelCapRejectsBeforeDecode() {
    // 读头后、分配前拒绝(根治 OpenCV imdecode 无分配前校验的门禁点)。
    const QString path = writePng({20, 20});   // 400 px
    janus::core::WicImageSource::setMaxPixelsForTest(100);
    QVERIFY(!m_source.open(path));
    janus::core::WicImageSource::setMaxPixelsForTest(-1);
    QVERIFY(m_source.open(path));
}

void WicImageSourceTest::openDoesNotRetainFileHandle() {
    // 设计 §2.2:读头即弃,decoder 句柄不驻留流对象——open 后文件应可
    // 立即删除(A5 句柄占用同型坑回归)。
    const QString path = writePng({8, 8});
    auto stream = m_source.open(path);
    QVERIFY(stream);
    QVERIFY2(QFile::remove(path), "open 后句柄不得驻留(删除应立即成功)");
    QVERIFY(stream->readFrame(0).isNull());   // 文件已删:失败而非崩溃
}

void WicImageSourceTest::canHandleMagicSniffing() {
    // 错后缀/无后缀走魔数嗅探;ftyp 只认 heic/avif 家族品牌(mp4 不认领)。
    const QByteArray png = QByteArray("\x89PNG\r\n\x1a\n", 8);
    QVERIFY(m_source.canHandle(png, QStringLiteral("x.bin")));
    const QByteArray jxr = QByteArray::fromHex("4949BC01");
    QVERIFY(m_source.canHandle(jxr, QStringLiteral("noext")));
    QByteArray avif = QByteArray::fromHex("00000018") + "ftypavif" + QByteArray(8, '\0');
    QVERIFY(m_source.canHandle(avif, QStringLiteral("x.bin")));
    QByteArray mp4 = QByteArray::fromHex("00000018") + "ftypisom" + QByteArray(8, '\0');
    QVERIFY(!m_source.canHandle(mp4, QStringLiteral("x.bin")));
    QVERIFY(!m_source.canHandle(QByteArray(16, '\x7f'), QStringLiteral("x.bin")));
    QVERIFY(m_source.canHandle(QByteArray(), QStringLiteral("photo.jxr")));
}

void WicImageSourceTest::supportedExtensionsScope() {
    const QStringList exts = m_source.supportedExtensions();
    QVERIFY(exts.contains(QStringLiteral("jxr")));
    QVERIFY(exts.contains(QStringLiteral("dds")));
    // 不广告主力源已覆盖或需系统扩展的格式(假可用防线,设计 §2.6)。
    QVERIFY(!exts.contains(QStringLiteral("png")));
    QVERIFY(!exts.contains(QStringLiteral("avif")));
    QVERIFY(!exts.contains(QStringLiteral("heic")));
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(WicImageSource, WicImageSourceTest)
#include "WicImageSourceTest.moc"
