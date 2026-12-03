#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include "SvgImageSource.h"  // 可测纯函数(经 core/src include 目录)

#include <QtTest>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

#if defined(JANUS_SVG_HAS_ZLIB)
#include <zlib.h>
#include <cstring>
#endif

using namespace janus;

namespace {

QString writeFile(const QDir& dir, const QString& name, const QByteArray& bytes) {
    const QString path = dir.absoluteFilePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    f.write(bytes);
    f.close();
    return path;
}

QByteArray svgWithSize(const QString& attrs) {
    return QStringLiteral(
               "<svg xmlns=\"http://www.w3.org/2000/svg\" "
               "xmlns:xlink=\"http://www.w3.org/1999/xlink\" %1>"
               "<rect width=\"100%\" height=\"100%\" fill=\"rgb(255,0,0)\"/></svg>")
        .arg(attrs)
        .toUtf8();
}

QImage openViaRegistry(const QString& path) {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("SvgOpen-%1").arg(path.size()));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto stream = ctx.imageSources()->open(path);
    if (!stream) return {};
    return stream->readFrame(0);
}

QSize openSize(const QString& path) {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SvgSize"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    auto stream = ctx.imageSources()->open(path);
    return stream ? stream->size() : QSize();
}

#if defined(JANUS_SVG_HAS_ZLIB)
QByteArray gzipCompress(const QByteArray& data) {
    z_stream zs;
    std::memset(&zs, 0, sizeof(zs));
    if (deflateInit2(&zs, Z_BEST_COMPRESSION, Z_DEFLATED, 15 + 16, 8,
                     Z_DEFAULT_STRATEGY) != Z_OK)
        return {};
    zs.next_in  = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData()));
    zs.avail_in = uInt(data.size());
    QByteArray out;
    char buf[32768];
    int ret = Z_OK;
    do {
        zs.next_out  = reinterpret_cast<Bytef*>(buf);
        zs.avail_out = sizeof(buf);
        ret = deflate(&zs, Z_FINISH);
        out.append(buf, int(sizeof(buf) - zs.avail_out));
    } while (ret != Z_STREAM_END);
    deflateEnd(&zs);
    return out;
}
#endif

bool svgzEnabled() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SvgzProbe"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    return ctx.imageSources()->supportedExtensions().contains(QStringLiteral("svgz"));
}

}  // namespace

class SvgImageSourceTest : public QObject {
    Q_OBJECT

private slots:
    void registersSvgSourceWithPriority();
    void exposesSvgExtension();
    void decodesValidSvgToRasterSize();
    void upscalesSmallSvg();
    void viewBoxOnlySizing();
    void emptySvgFallsBackToSquare();
    void clampsOversizeSvg();
    void rejectsInvalidSvg();
    void rejectsOversizeInputNoFallback();
    void rendersInternalContent();
    void stripsExternalImageReference();
    void keepsInlineAndFragmentReferences();
    void handlesChinesePath();
    void chooseRasterSizeBoundaries();
    void sanitizePureFunction();
    void gunzipPureFunction();
    void decodesSvgz();
    void rejectsSvgzBomb();
};

// ---- 注册 / 扩展名 / 优先级 ----

void SvgImageSourceTest::registersSvgSourceWithPriority() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SvgReg"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const QStringList names = ctx.imageSources()->sourceNames();
    QVERIFY(names.contains(QStringLiteral("SvgImageSource")));
    // 优先级高于 QtImageSource,才能抢在 qsvg imageformat 插件之前认领 .svg。
    QVERIFY(names.indexOf(QStringLiteral("SvgImageSource")) <
            names.indexOf(QStringLiteral("QtImageSource")));
}

void SvgImageSourceTest::exposesSvgExtension() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("SvgExt"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    const QStringList exts = ctx.imageSources()->supportedExtensions();
    QVERIFY(exts.contains(QStringLiteral("svg")));
    if (svgzEnabled())
        QVERIFY(exts.contains(QStringLiteral("svgz")));
}

// ---- 解码 / 尺寸决策(行为经 registry)----

void SvgImageSourceTest::decodesValidSvgToRasterSize() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeFile(dir, QStringLiteral("box.svg"),
                                svgWithSize(QStringLiteral("width=\"64\" height=\"64\" "
                                                           "viewBox=\"0 0 64 64\"")));
    const QImage img = openViaRegistry(p);
    QVERIFY(!img.isNull());
    QCOMPARE(img.format(), QImage::Format_ARGB32);
    // defaultSize 64x64 → 长边上采样到 kSvgTargetLongSide。
    QCOMPARE(img.size(), core::svgChooseRasterSize(QSize(64, 64)));
    QCOMPARE(img.size(), QSize(core::kSvgTargetLongSide, core::kSvgTargetLongSide));
}

void SvgImageSourceTest::upscalesSmallSvg() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeFile(dir, QStringLiteral("tiny.svg"),
                                svgWithSize(QStringLiteral("width=\"32\" height=\"32\" "
                                                           "viewBox=\"0 0 32 32\"")));
    const QSize sz = openSize(p);
    QCOMPARE(std::max(sz.width(), sz.height()), core::kSvgTargetLongSide);
}

void SvgImageSourceTest::viewBoxOnlySizing() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    // 仅 viewBox(阶段B实测:defaultSize == viewBox 尺寸 300x150)。
    const QString p = writeFile(dir, QStringLiteral("vb.svg"),
                                svgWithSize(QStringLiteral("viewBox=\"0 0 300 150\"")));
    const QSize sz = openSize(p);
    QVERIFY(!sz.isEmpty());
    QCOMPARE(sz, core::svgChooseRasterSize(QSize(300, 150)));
    // 2:1 宽高比保持。
    QCOMPARE(sz.width(), sz.height() * 2);
}

void SvgImageSourceTest::emptySvgFallsBackToSquare() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    // 无尺寸无内容 → defaultSize 0x0 → 兜底方形(再按常规上采样)。
    const QString p = writeFile(dir, QStringLiteral("empty.svg"),
        QByteArrayLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>"));
    const QImage img = openViaRegistry(p);
    QVERIFY(!img.isNull());
    QCOMPARE(img.width(), img.height());  // 方形
    QCOMPARE(img.size(), core::svgChooseRasterSize(QSize(0, 0)));
}

void SvgImageSourceTest::clampsOversizeSvg() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeFile(dir, QStringLiteral("huge.svg"),
                                svgWithSize(QStringLiteral("width=\"100000\" height=\"100000\" "
                                                           "viewBox=\"0 0 100000 100000\"")));
    const QImage img = openViaRegistry(p);
    QVERIFY(!img.isNull());
    QVERIFY(img.width() <= core::kSvgMaxSide);
    QVERIFY(img.height() <= core::kSvgMaxSide);
    QVERIFY(qint64(img.width()) * img.height() <= core::kSvgMaxPixels);
}

void SvgImageSourceTest::rejectsInvalidSvg() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString bad = writeFile(dir, QStringLiteral("bad.svg"),
                                  QByteArrayLiteral("this is not svg at all"));
    QVERIFY(openViaRegistry(bad).isNull());
    const QString empty = writeFile(dir, QStringLiteral("blank.svg"), QByteArray());
    QVERIFY(openViaRegistry(empty).isNull());
}

void SvgImageSourceTest::rejectsOversizeInputNoFallback() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    // 合法但超 kSvgMaxInputBytes 的 SVG(空白填充):SvgImageSource 原始文件门拒绝。
    QByteArray big = QByteArrayLiteral(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\">"
        "<rect width=\"16\" height=\"16\"/>");
    big.append(QByteArray(int(core::kSvgMaxInputBytes) + 1024, ' '));
    big.append("</svg>");
    const QString p = writeFile(dir, QStringLiteral("huge_input.svg"), big);
    // 关键回归(高1):QtImageSource 已排除 svg,拒绝后不回退到无护栏 qsvg 通道 → 仍为空。
    QVERIFY(openViaRegistry(p).isNull());
}

// ---- 安全:外链剥离(行为端到端)----

void SvgImageSourceTest::rendersInternalContent() {
    // 正对照:内联 <rect> 红块应真渲染(证明后续「外链不渲染」非渲染坏了)。
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeFile(dir, QStringLiteral("red.svg"),
                                svgWithSize(QStringLiteral("width=\"64\" height=\"64\" "
                                                           "viewBox=\"0 0 64 64\"")));
    const QImage img = openViaRegistry(p);
    QVERIFY(!img.isNull());
    const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
    QCOMPARE(c.red(), 255);
    QVERIFY(c.alpha() > 250);
}

void SvgImageSourceTest::stripsExternalImageReference() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    // 本机一张纯红 PNG,恶意 SVG 用 <image href> 引用它铺满画布。
    QImage red(8, 8, QImage::Format_ARGB32);
    red.fill(QColor(255, 0, 0));
    const QString pngPath = dir.absoluteFilePath(QStringLiteral("secret.png"));
    QVERIFY(red.save(pngPath, "PNG"));

    const QByteArray evil =
        QStringLiteral(
            "<svg xmlns=\"http://www.w3.org/2000/svg\" "
            "xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
            "width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
            "<image x=\"0\" y=\"0\" width=\"64\" height=\"64\" xlink:href=\"%1\"/></svg>")
            .arg(pngPath)
            .toUtf8();
    const QString p = writeFile(dir, QStringLiteral("evil.svg"), evil);

    const QImage img = openViaRegistry(p);
    QVERIFY(!img.isNull());
    // 净化剥掉了外链 → 画布应保持透明,绝不出现被引用文件的红色。
    const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
    QCOMPARE(c.alpha(), 0);
}

void SvgImageSourceTest::keepsInlineAndFragmentReferences() {
    // 净化保留 #片段与 data: 内联:此 SVG 用 <use href="#r"> 复用一个红 rect。
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QByteArray svg =
        QByteArrayLiteral(
            "<svg xmlns=\"http://www.w3.org/2000/svg\" "
            "xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
            "width=\"64\" height=\"64\" viewBox=\"0 0 64 64\">"
            "<defs><rect id=\"r\" width=\"64\" height=\"64\" fill=\"rgb(0,200,0)\"/></defs>"
            "<use xlink:href=\"#r\"/></svg>");
    const QString p = writeFile(dir, QStringLiteral("use.svg"), svg);
    const QImage img = openViaRegistry(p);
    QVERIFY(!img.isNull());
    const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
    QVERIFY(c.green() > 150);      // <use> 的内部引用照常渲染
    QVERIFY(c.alpha() > 250);
}

void SvgImageSourceTest::handlesChinesePath() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString p = writeFile(dir, QStringLiteral("矢量图_测试.svg"),
                                svgWithSize(QStringLiteral("width=\"48\" height=\"48\" "
                                                           "viewBox=\"0 0 48 48\"")));
    QVERIFY(!openViaRegistry(p).isNull());
}

// ---- 纯函数直测 ----

void SvgImageSourceTest::chooseRasterSizeBoundaries() {
    using core::svgChooseRasterSize;
    // 0x0 → 兜底方形并上采样。
    const QSize z = svgChooseRasterSize(QSize(0, 0));
    QCOMPARE(z.width(), z.height());
    QVERIFY(z.width() >= 1);
    // 1x1 → 上采样到目标长边。
    QCOMPARE(std::max(svgChooseRasterSize(QSize(1, 1)).width(),
                      svgChooseRasterSize(QSize(1, 1)).height()),
             core::kSvgTargetLongSide);
    // 极端宽高比 10000x1 → 单边钳制,窄维至少 1。
    const QSize a = svgChooseRasterSize(QSize(10000, 1));
    QVERIFY(a.width() <= core::kSvgMaxSide);
    QVERIFY(a.height() >= 1);
    QVERIFY(qint64(a.width()) * a.height() <= core::kSvgMaxPixels);
}

void SvgImageSourceTest::sanitizePureFunction() {
    using core::svgSanitize;
    const QByteArray in = QByteArrayLiteral(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" "
        "xmlns:xlink=\"http://www.w3.org/1999/xlink\">"
        "<image xlink:href=\"http://evil.example/track.png\"/>"
        "<image href=\"C:/secret/pass.png\"/>"
        "<image href=\"data:image/png;base64,AAAA\"/>"
        "<use xlink:href=\"#frag\"/></svg>");
    const QByteArray out = svgSanitize(in);
    QVERIFY(!out.isEmpty());
    QVERIFY(!out.contains("evil.example"));      // 外部 http 剥离
    QVERIFY(!out.contains("C:/secret"));         // 外部本地路径剥离
    QVERIFY(!out.contains("data:image/png"));    // 内嵌 data: 位图剥离(防 load 期解码 DoS)
    QVERIFY(out.contains("#frag"));              // 内部片段保留

    // xml-stylesheet PI 必须被剥离(否则 QtSvg 读外部 CSS 文件)。
    const QByteArray withPi = QByteArrayLiteral(
        "<?xml-stylesheet type=\"text/css\" href=\"C:/evil.css\"?>"
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"8\" height=\"8\"/>");
    const QByteArray sanitizedPi = svgSanitize(withPi);
    QVERIFY(!sanitizedPi.contains("xml-stylesheet"));
    QVERIFY(!sanitizedPi.contains("evil.css"));

    // 坏 XML → 返回空(open 据此回退)。
    QVERIFY(svgSanitize(QByteArrayLiteral("<svg><unclosed>")).isEmpty());
}

void SvgImageSourceTest::gunzipPureFunction() {
    using core::svgBoundedGunzip;
    // 非 gzip 明文直通。
    const QByteArray plain = QByteArrayLiteral("<svg/>plain");
    QCOMPARE(svgBoundedGunzip(plain, core::kSvgMaxDecompressBytes), plain);
#if defined(JANUS_SVG_HAS_ZLIB)
    if (!svgzEnabled()) QSKIP("core 未启用 zlib");
    const QByteArray payload = QByteArrayLiteral("<svg>hello svgz roundtrip</svg>");
    const QByteArray gz = gzipCompress(payload);
    QVERIFY(gz.size() >= 2 && quint8(gz[0]) == 0x1f && quint8(gz[1]) == 0x8b);
    QCOMPARE(svgBoundedGunzip(gz, core::kSvgMaxDecompressBytes), payload);
    // 超限 → 返回空(限界 abort)。
    QVERIFY(svgBoundedGunzip(gz, 4).isEmpty());
#else
    // 无 zlib:gzip 输入被拒绝(返回空)。
    QVERIFY(svgBoundedGunzip(QByteArrayLiteral("\x1f\x8b\x08\x00rest"),
                             core::kSvgMaxDecompressBytes).isEmpty());
#endif
}

// ---- svgz(zlib 门控)----

void SvgImageSourceTest::decodesSvgz() {
#if defined(JANUS_SVG_HAS_ZLIB)
    if (!svgzEnabled()) QSKIP("core 未启用 zlib");
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QByteArray gz = gzipCompress(
        svgWithSize(QStringLiteral("width=\"64\" height=\"64\" viewBox=\"0 0 64 64\"")));
    const QString p = writeFile(dir, QStringLiteral("v.svgz"), gz);
    QVERIFY(!openViaRegistry(p).isNull());
#else
    QSKIP("构建未启用 zlib,svgz 不支持");
#endif
}

void SvgImageSourceTest::rejectsSvgzBomb() {
#if defined(JANUS_SVG_HAS_ZLIB)
    if (!svgzEnabled()) QSKIP("core 未启用 zlib");
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    // 解压态远超上限的高压缩比 svgz:重复字节,压缩后极小。
    QByteArray big(int(core::kSvgMaxDecompressBytes) + (4 << 20), 'A');
    const QByteArray gz = gzipCompress(big);
    QVERIFY(gz.size() < big.size() / 100);  // 确证高压缩比
    const QString p = writeFile(dir, QStringLiteral("bomb.svgz"), gz);
    // boundedGunzip 中途 abort → open 返回空 → 图为空。
    QVERIFY(openViaRegistry(p).isNull());
#else
    QSKIP("构建未启用 zlib,svgz 不支持");
#endif
}

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(SvgImageSource, SvgImageSourceTest)
#include "SvgImageSourceTest.moc"
