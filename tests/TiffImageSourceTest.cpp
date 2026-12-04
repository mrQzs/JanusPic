#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include "TiffImageSource.h"   // 直编直测(未导出):open 期 codec 校验

#include <tiffio.h>

#include <QtTest>
#include <QColorSpace>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

#include <cstdint>
#include <vector>

using namespace janus;

namespace {

struct Rgba {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

void writeTiffDirectory(TIFF* tiff, uint32_t width, uint32_t height, Rgba color) {
    TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, width);
    TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, height);
    TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, 3);
    TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 8);
    TIFFSetField(tiff, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
    TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
    TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
    TIFFSetField(tiff, TIFFTAG_COMPRESSION, COMPRESSION_NONE);
    TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, height);

    std::vector<uint8_t> row(size_t(width) * 3);
    for (uint32_t x = 0; x < width; ++x) {
        row[size_t(x) * 3 + 0] = color.r;
        row[size_t(x) * 3 + 1] = color.g;
        row[size_t(x) * 3 + 2] = color.b;
    }
    for (uint32_t y = 0; y < height; ++y) {
        QVERIFY(TIFFWriteScanline(tiff, row.data(), y, 0) >= 0);
    }
    QVERIFY(TIFFWriteDirectory(tiff) == 1);
}

QString makeTiff(const QDir& dir, const QString& name, const std::vector<Rgba>& frames) {
    const QString path = dir.absoluteFilePath(name);
#ifdef Q_OS_WIN
    TIFF* tiff = TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), "w");
#else
    TIFF* tiff = TIFFOpen(path.toUtf8().constData(), "w");
#endif
    Q_ASSERT(tiff);
    for (const Rgba color : frames) {
        writeTiffDirectory(tiff, 32, 24, color);
    }
    TIFFClose(tiff);
    return path;
}

QColor pixelColor(const QImage& image) {
    return image.convertToFormat(QImage::Format_RGBA8888).pixelColor(0, 0);
}

// --- 16b:16-bit fixture(libTIFF 手写,六维组合参数化,设计 D6) ---

struct DeepSpec {
    uint32_t width = 32;
    uint32_t height = 24;
    uint16_t spp = 3;                    // 1(灰)/3(RGB)/4(RGBA)
    bool     tiled = false;              // false=strip true=tile(16×16)
    bool     explicitSampleFormat = true;// false=缺省(不写 tag)
    uint16_t planar = PLANARCONFIG_CONTIG;
    int      extraSample = EXTRASAMPLE_UNASSALPHA;  // spp=4 用;-1=不写 tag
    uint16_t orientation = ORIENTATION_TOPLEFT;
    uint16_t compression = COMPRESSION_NONE;
    uint32_t rowsPerStrip = 7;           // 缺省非整除高度,覆盖尾 strip
    bool     bigEndian = false;          // true=以大端序写出("wb" 模式)
};

// 可预测像素:通道 c 在 (x,y) 的 16-bit 值。模 65521(质数)避开 257 整倍数,
// 证明读到的是真 16-bit 而非 8 升 16 填充。
uint16_t deepValue(uint32_t x, uint32_t y, int c) {
    return uint16_t((x * 5003u + y * 271u + uint32_t(c) * 12345u) % 65521u);
}

void writeDeepTiffDirectory(TIFF* tiff, const DeepSpec& s) {
    TIFFSetField(tiff, TIFFTAG_IMAGEWIDTH, s.width);
    TIFFSetField(tiff, TIFFTAG_IMAGELENGTH, s.height);
    TIFFSetField(tiff, TIFFTAG_SAMPLESPERPIXEL, s.spp);
    TIFFSetField(tiff, TIFFTAG_BITSPERSAMPLE, 16);
    TIFFSetField(tiff, TIFFTAG_ORIENTATION, s.orientation);
    TIFFSetField(tiff, TIFFTAG_PLANARCONFIG, s.planar);
    TIFFSetField(tiff, TIFFTAG_PHOTOMETRIC,
                 s.spp == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB);
    TIFFSetField(tiff, TIFFTAG_COMPRESSION, s.compression);
    if (s.explicitSampleFormat)
        TIFFSetField(tiff, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT);
    if (s.spp == 4 && s.extraSample >= 0) {
        const uint16_t extras[1] = {uint16_t(s.extraSample)};
        TIFFSetField(tiff, TIFFTAG_EXTRASAMPLES, 1, extras);
    }

    if (s.tiled) {
        Q_ASSERT(s.planar == PLANARCONFIG_CONTIG);
        TIFFSetField(tiff, TIFFTAG_TILEWIDTH, 16);
        TIFFSetField(tiff, TIFFTAG_TILELENGTH, 16);
        std::vector<uint16_t> tile(size_t(16) * 16 * s.spp, 0);
        for (uint32_t ty = 0; ty < s.height; ty += 16) {
            for (uint32_t tx = 0; tx < s.width; tx += 16) {
                for (uint32_t dy = 0; dy < 16; ++dy) {
                    for (uint32_t dx = 0; dx < 16; ++dx) {
                        const uint32_t x = tx + dx, y = ty + dy;
                        for (int c = 0; c < int(s.spp); ++c) {
                            tile[(size_t(dy) * 16 + dx) * s.spp + size_t(c)] =
                                (x < s.width && y < s.height) ? deepValue(x, y, c) : 0;
                        }
                    }
                }
                QVERIFY(TIFFWriteTile(tiff, tile.data(), tx, ty, 0, 0) >= 0);
            }
        }
    } else if (s.planar == PLANARCONFIG_SEPARATE) {
        TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, s.height);
        std::vector<uint16_t> row(s.width);
        for (uint16_t c = 0; c < s.spp; ++c) {
            for (uint32_t y = 0; y < s.height; ++y) {
                for (uint32_t x = 0; x < s.width; ++x) row[x] = deepValue(x, y, c);
                QVERIFY(TIFFWriteScanline(tiff, row.data(), y, c) >= 0);
            }
        }
    } else {
        TIFFSetField(tiff, TIFFTAG_ROWSPERSTRIP, s.rowsPerStrip);
        std::vector<uint16_t> row(size_t(s.width) * s.spp);
        for (uint32_t y = 0; y < s.height; ++y) {
            for (uint32_t x = 0; x < s.width; ++x)
                for (int c = 0; c < int(s.spp); ++c)
                    row[size_t(x) * s.spp + size_t(c)] = deepValue(x, y, c);
            QVERIFY(TIFFWriteScanline(tiff, row.data(), y, 0) >= 0);
        }
    }
    QVERIFY(TIFFWriteDirectory(tiff) == 1);
}

QString makeDeepTiff(const QDir& dir, const QString& name, const DeepSpec& spec) {
    const QString path = dir.absoluteFilePath(name);
    const char* mode = spec.bigEndian ? "wb" : "w";  // 'b' = 大端序写出
#ifdef Q_OS_WIN
    TIFF* tiff = TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), mode);
#else
    TIFF* tiff = TIFFOpen(path.toUtf8().constData(), mode);
#endif
    Q_ASSERT(tiff);
    writeDeepTiffDirectory(tiff, spec);
    TIFFClose(tiff);
    return path;
}

QRgba64 px64(const QImage& img, int x, int y) {
    return reinterpret_cast<const QRgba64*>(img.constScanLine(y))[x];
}

#define VERIFY_DEEP_RGB(img, x, y)                                        \
    do {                                                                  \
        const QRgba64 p = px64(img, x, y);                                \
        QCOMPARE(p.red(), deepValue(uint32_t(x), uint32_t(y), 0));        \
        QCOMPARE(p.green(), deepValue(uint32_t(x), uint32_t(y), 1));      \
        QCOMPARE(p.blue(), deepValue(uint32_t(x), uint32_t(y), 2));       \
    } while (false)

}  // namespace

class TiffImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void registersTiffSource();
    void decodesSingleFrameTiff();
    void exposesMultiPageFrames();
    // 16b:16-bit 直读路径(设计 D6)
    void sixteenBitStripRgbDecodesToRgba64();
    void sixteenBitTiledRgbDecodesToRgba64();
    void sixteenBitRgbaKeepsAlpha();
    void sixteenBitRgbaWithoutExtraSamplesStillDeep();
    void sixteenBitGrayDecodesToGrayscale16();
    void associatedAlphaFallsBackToEightBit();
    void planarSeparateFallsBackToEightBit();
    void nonTopLeftOrientationFallsBack();
    void mixedDepthMultiPageDecodesPerDirectory();
    // 16b Codex 复核补充:D6 声明支持但首版未测的三类组合
    void sixteenBitLzwCompressedDecodesDeep();
    void sixteenBitBigEndianDecodesDeep();
    void sixteenBitSingleRowStripsDecodeDeep();
    // T7.2:ICC tag 提取(文件锚)+ registry 全链归一(设计 T7 §5)
    void extractsIccProfileToFrame();
    void iccTiffNormalizesEndToEnd();
    // 5DS CR2 镜像面:未配置压缩编解码器须在 open 期被拒(回退链前提)
    void rejectsUnconfiguredCodecAtOpen();

private:
    QImage openSingleFrame(const QString& path, int frame = 0) {
        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("TiffDeep-%1").arg(m_cfgSeq++));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        auto stream = ctx.imageSources()->open(path);
        if (!stream) return {};
        return stream->readFrame(frame);
    }
    int m_cfgSeq = 0;
};

namespace {
// T7.2:带 ICC tag 的单页 RGB 样张(profile 字节自 QColorSpace 生成,
// 与产品同一解析通道,零外部资产)。
QString makeIccTiff(const QDir& dir, const QString& name, const QColorSpace& cs) {
    const QString path = dir.absoluteFilePath(name);
#ifdef Q_OS_WIN
    TIFF* tiff = TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), "w");
#else
    TIFF* tiff = TIFFOpen(path.toUtf8().constData(), "w");
#endif
    Q_ASSERT(tiff);
    const QByteArray icc = cs.iccProfile();
    Q_ASSERT(!icc.isEmpty());
    TIFFSetField(tiff, TIFFTAG_ICCPROFILE, uint32_t(icc.size()), icc.constData());
    writeTiffDirectory(tiff, 32, 24, {200, 80, 30});
    TIFFClose(tiff);
    return path;
}
}  // namespace

// T7.2:整数路径 ICC tag 如实提取到帧元数据(转换不在源侧——单点在
// DocumentSession worker);32F 分支不提取(代码路径无调用,科研值域
// 豁免,设计 §1 G3)。
void TiffImageSourceTest::extractsIccProfileToFrame() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = makeIccTiff(QDir(tmp.path()), QStringLiteral("icc.tif"),
                                     QColorSpace(QColorSpace::AdobeRgb));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffIcc"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto stream = ctx.imageSources()->open(path);
    QVERIFY(stream);
    const QImage frame = stream->readFrame(0);
    QVERIFY(!frame.isNull());
    QVERIFY(frame.colorSpace().isValid());
    QCOMPARE(frame.colorSpace(), QColorSpace(QColorSpace::AdobeRgb));
    QCOMPARE(pixelColor(frame), QColor(200, 80, 30, 255));   // 源侧不转换
}

// T7:registry 全链(TIFF 文件锚,PNG writer 不嵌 ICC 时的稳定 E2E)——
// AdobeRGB TIFF 开图后缓存真值已归一 sRGB 且像素与独立参照一致。
void TiffImageSourceTest::iccTiffNormalizesEndToEnd() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = makeIccTiff(QDir(tmp.path()), QStringLiteral("icc-e2e.tif"),
                                     QColorSpace(QColorSpace::AdobeRgb));
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffIccE2E"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto* doc = ctx.document();
    QVERIFY(doc->open(path));
    QTRY_VERIFY_WITH_TIMEOUT(!doc->currentImage().isNull(), 5000);
    QCOMPARE(doc->currentImage().colorSpace(), QColorSpace(QColorSpace::SRgb));
    QImage ref(8, 8, QImage::Format_RGB32);
    ref.fill(QColor(200, 80, 30));
    ref.setColorSpace(QColorSpace(QColorSpace::AdobeRgb));
    ref.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    QCOMPARE(doc->currentImage().pixel(3, 3), ref.pixel(3, 3));
}

void TiffImageSourceTest::registersTiffSource() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffSource"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList names = ctx.imageSources()->sourceNames();
    QVERIFY(names.contains(QStringLiteral("QtImageSource")));
    QVERIFY(names.contains(QStringLiteral("TiffImageSource")));
    QVERIFY(ctx.imageSources()->supportedExtensions().contains(QStringLiteral("tif")));
    QVERIFY(names.indexOf(QStringLiteral("TiffImageSource")) < names.indexOf(QStringLiteral("QtImageSource")));
}

void TiffImageSourceTest::decodesSingleFrameTiff() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString tiff = makeTiff(dir, QStringLiteral("single.tif"), {{220, 40, 30}});

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffSingle"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto stream = ctx.imageSources()->open(tiff);
    QVERIFY(stream);
    QCOMPARE(stream->size(), QSize(32, 24));
    QCOMPARE(stream->frameCount(), 1);

    const QImage frame = stream->readFrame(0);
    QVERIFY(!frame.isNull());
    QCOMPARE(pixelColor(frame), QColor(220, 40, 30, 255));
}

void TiffImageSourceTest::exposesMultiPageFrames() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString tiff = makeTiff(dir, QStringLiteral("multi.tiff"),
                                  {{10, 80, 200}, {30, 180, 70}});

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffMulti"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto stream = ctx.imageSources()->open(tiff);
    QVERIFY(stream);
    QCOMPARE(stream->frameCount(), 2);
    QCOMPARE(pixelColor(stream->readFrame(0)), QColor(10, 80, 200, 255));
    QCOMPARE(pixelColor(stream->readFrame(1)), QColor(30, 180, 70, 255));
    QVERIFY(stream->readFrame(2).isNull());
}

void TiffImageSourceTest::sixteenBitStripRgbDecodesToRgba64() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s;  // 32×24 spp=3 strip(RowsPerStrip=7,尾 strip 不满)显式 UINT
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("rgb16.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGBA64);
    QCOMPARE(img.size(), QSize(32, 24));
    VERIFY_DEEP_RGB(img, 0, 0);
    VERIFY_DEEP_RGB(img, 31, 0);
    VERIFY_DEEP_RGB(img, 0, 23);
    VERIFY_DEEP_RGB(img, 31, 23);
    VERIFY_DEEP_RGB(img, 15, 11);
    QCOMPARE(px64(img, 15, 11).alpha(), quint16(65535));
}

void TiffImageSourceTest::sixteenBitTiledRgbDecodesToRgba64() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s;
    s.width = 48; s.height = 40; s.tiled = true;   // 16×16 tile,40 行尾 tile 半空
    s.explicitSampleFormat = false;                 // SampleFormat 缺省分支
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("rgb16t.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGBA64);
    QCOMPARE(img.size(), QSize(48, 40));
    VERIFY_DEEP_RGB(img, 0, 0);
    VERIFY_DEEP_RGB(img, 47, 39);  // 边缘 tile 裁剪区
    VERIFY_DEEP_RGB(img, 16, 16);  // tile 边界交点
    VERIFY_DEEP_RGB(img, 33, 25);
}

void TiffImageSourceTest::sixteenBitRgbaKeepsAlpha() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.spp = 4;  // ExtraSamples=UNASSALPHA
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("rgba16.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGBA64);
    const QRgba64 p = px64(img, 5, 6);
    QCOMPARE(p.red(), deepValue(5, 6, 0));
    QCOMPARE(p.green(), deepValue(5, 6, 1));
    QCOMPARE(p.blue(), deepValue(5, 6, 2));
    QCOMPARE(p.alpha(), deepValue(5, 6, 3));  // alpha 通道 16-bit 保真
}

void TiffImageSourceTest::sixteenBitRgbaWithoutExtraSamplesStillDeep() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.spp = 4; s.extraSample = -1;  // 未声明 ExtraSamples 的野生 RGBA
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("rgba16nx.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGBA64);
    QCOMPARE(px64(img, 3, 2).alpha(), deepValue(3, 2, 3));
}

void TiffImageSourceTest::sixteenBitGrayDecodesToGrayscale16() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.spp = 1;
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("gray16.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_Grayscale16);
    const auto* row = reinterpret_cast<const quint16*>(img.constScanLine(11));
    QCOMPARE(row[15], deepValue(15, 11, 0));
    QCOMPARE(row[0], deepValue(0, 11, 0));
}

void TiffImageSourceTest::associatedAlphaFallsBackToEightBit() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.spp = 4; s.extraSample = EXTRASAMPLE_ASSOCALPHA;  // 预乘:回退
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("assoc16.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_ARGB32);
}

void TiffImageSourceTest::planarSeparateFallsBackToEightBit() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.planar = PLANARCONFIG_SEPARATE;
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("sep16.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_ARGB32);
    // 回退路径降 8:高字节近似(libTIFF RGBA 接口 16→8 取高 8 位)
    const QColor c = img.pixelColor(0, 0);
    QVERIFY(qAbs(c.red() - (deepValue(0, 0, 0) >> 8)) <= 1);
    QVERIFY(qAbs(c.green() - (deepValue(0, 0, 1) >> 8)) <= 1);
}

void TiffImageSourceTest::nonTopLeftOrientationFallsBack() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.orientation = ORIENTATION_BOTLEFT;  // 方向翻转交给 8-bit 路径
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("bot16.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_ARGB32);
}

void TiffImageSourceTest::mixedDepthMultiPageDecodesPerDirectory() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("mixed.tif"));
#ifdef Q_OS_WIN
    TIFF* tiff = TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), "w");
#else
    TIFF* tiff = TIFFOpen(path.toUtf8().constData(), "w");
#endif
    QVERIFY(tiff);
    writeTiffDirectory(tiff, 32, 24, {200, 100, 50});  // 页 0:8-bit
    writeDeepTiffDirectory(tiff, DeepSpec{});          // 页 1:16-bit
    TIFFClose(tiff);

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TiffMixed"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto stream = ctx.imageSources()->open(path);
    QVERIFY(stream);
    QCOMPARE(stream->frameCount(), 2);
    QCOMPARE(stream->readFrame(0).format(), QImage::Format_ARGB32);   // 逐页判定
    const QImage deep = stream->readFrame(1);
    QCOMPARE(deep.format(), QImage::Format_RGBA64);
    VERIFY_DEEP_RGB(deep, 15, 11);
}

void TiffImageSourceTest::sixteenBitLzwCompressedDecodesDeep() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.compression = COMPRESSION_LZW;  // Encoded 接口透明解压
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("lzw16.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGBA64);
    VERIFY_DEEP_RGB(img, 0, 0);
    VERIFY_DEEP_RGB(img, 31, 23);
    VERIFY_DEEP_RGB(img, 15, 11);
}

void TiffImageSourceTest::sixteenBitBigEndianDecodesDeep() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.bigEndian = true;  // libTIFF 负责字节序换向,读回 native 序
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("be16.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGBA64);
    VERIFY_DEEP_RGB(img, 0, 0);
    VERIFY_DEEP_RGB(img, 31, 23);  // 值精确匹配即证明 swab 正确(deepValue 非对称)
    VERIFY_DEEP_RGB(img, 15, 11);
}

void TiffImageSourceTest::sixteenBitSingleRowStripsDecodeDeep() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    DeepSpec s; s.rowsPerStrip = 1;  // 每行一 strip 的极端分条
    const QImage img = openSingleFrame(makeDeepTiff(QDir(tmp.path()),
                                                    QStringLiteral("rps1.tif"), s));
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_RGBA64);
    VERIFY_DEEP_RGB(img, 0, 0);
    VERIFY_DEEP_RGB(img, 31, 23);
}

namespace {

// 手拼最小 OJPEG(Compression=6)单页 TIFF——libtiff 写不出自己未配置的
// 压缩,只能按 TIFF 6.0 布局直排字节:II 头 + 7 条目 IFD(tag 升序)+
// 假 JPEG strip(不会被读到:open 期已拒)。
QString makeOjpegTiff(const QDir& dir, const QString& name) {
    QByteArray b;
    auto u16 = [&b](quint16 v) {
        b.append(char(v & 0xFF));
        b.append(char(v >> 8));
    };
    auto u32 = [&b](quint32 v) {
        for (int i = 0; i < 4; ++i) b.append(char((v >> (8 * i)) & 0xFF));
    };
    auto entry = [&](quint16 tag, quint16 type, quint32 count, quint32 value) {
        u16(tag); u16(type); u32(count); u32(value);
    };
    b.append("II", 2); u16(42); u32(8);              // LE 头,IFD0@8
    u16(7);                                          // 7 条目
    constexpr quint32 kDataOffset = 8 + 2 + 7 * 12 + 4;   // = 98
    entry(256, 3, 1, 32);            // ImageWidth
    entry(257, 3, 1, 24);            // ImageLength
    entry(259, 3, 1, 6);             // Compression = 旧式 JPEG(OJPEG)
    entry(262, 3, 1, 6);             // Photometric = YCbCr
    entry(273, 4, 1, kDataOffset);   // StripOffsets
    entry(278, 3, 1, 24);            // RowsPerStrip
    entry(279, 4, 1, 16);            // StripByteCounts
    u32(0);                          // 无下一 IFD
    b.append(16, char(0xEE));        // 假 strip 数据
    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(b) != b.size())
        qFatal("cannot write ojpeg fixture: %s", qPrintable(path));
    return path;
}

}  // namespace

// Codex 复审(高,5DS CR2 镜像面):registry 只回退 open 失败,readFrame
// 空帧不回退——IFD0 压缩编解码器未编入 libtiff(如 OJPEG)时 open 必须拒,
// 否则首帧注定空且 WIC/Qt 永无机会。直测源级契约(registry 级结果取决于
// 本机 Qt tiff 插件/WIC 对 OJPEG 的支持面,不可移植);若未来 libtiff 启
// 用 OJPEG,该形态转为可解,守卫不适用即跳过。
void TiffImageSourceTest::rejectsUnconfiguredCodecAtOpen() {
    if (TIFFIsCODECConfigured(COMPRESSION_OJPEG))
        QSKIP("本 libtiff 已配置 OJPEG,守卫形态不适用");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path =
        makeOjpegTiff(QDir(tmp.path()), QStringLiteral("ojpeg.tif"));
    core::TiffImageSource src;
    QVERIFY(src.canHandle(QByteArray::fromHex("49492A00"), path));
    QVERIFY2(!src.open(path),
             "未配置压缩的 TIFF 必须在 open 期被拒(回退链前提)");
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(TiffImageSource) {
    QCoreApplication app(argc, argv);
    TiffImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "TiffImageSourceTest.moc"
