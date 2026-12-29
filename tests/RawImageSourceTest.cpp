#include "TestDng.h"

#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/RawDevelop.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QByteArray>
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QResource>
#include <QScopeGuard>
#include <QStringList>
#include <QTemporaryDir>

#if defined(_MSC_VER)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace janus;

namespace {

QString makeCorruptRaw(const QDir& dir, const QString& name) {
    const QString path = dir.absoluteFilePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))       // 前置失败必须炸,含 release
        qFatal("cannot write corrupt raw fixture: %s", qPrintable(path));
    file.write("not a valid raw file");
    return path;
}

// Minimal uncompressed Qt RCC v1 binary archive mounting a single "/sample.dng" file.
QByteArray makeSingleSampleDngRcc(const QByteArray& payload) {
    auto appendBe32 = [](QByteArray& out, quint32 v) {
        const char b[4] = {
            static_cast<char>((v >> 24) & 0xFFu),
            static_cast<char>((v >> 16) & 0xFFu),
            static_cast<char>((v >> 8) & 0xFFu),
            static_cast<char>(v & 0xFFu),
        };
        out.append(b, 4);
    };
    const quint32 payloadLen = static_cast<quint32>(payload.size());
    const quint32 dataOffset = 20u;
    const quint32 namesOffset = dataOffset + 4u + payloadLen;
    const quint32 treeOffset = namesOffset + 26u;

    QByteArray rcc;
    rcc.reserve(static_cast<qsizetype>(treeOffset + 28u));
    rcc.append("qres", 4);
    appendBe32(rcc, 1u);
    appendBe32(rcc, treeOffset);
    appendBe32(rcc, dataOffset);
    appendBe32(rcc, namesOffset);

    appendBe32(rcc, payloadLen);
    rcc.append(payload);

    static constexpr unsigned char kSampleDngNameEntry[26] = {
        0x00, 0x0A, 0x07, 0x2B, 0x7B, 0xC7,
        0x00, 's', 0x00, 'a', 0x00, 'm', 0x00, 'p', 0x00, 'l',
        0x00, 'e', 0x00, '.', 0x00, 'd', 0x00, 'n', 0x00, 'g'
    };
    rcc.append(reinterpret_cast<const char*>(kSampleDngNameEntry), 26);

    static constexpr unsigned char kSingleFileTree[28] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00
    };
    rcc.append(reinterpret_cast<const char*>(kSingleFileTree), 28);
    return rcc;
}

}  // namespace

class RawImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    void delayLoadsAndDecodesUnicodeSyntheticDng();
    void registersRawSource();
    void advertisesCommonRawExtensions();
    void rejectsCorruptRawWithoutFallback();
    void rejectsCorruptRawWithTiffMagicWithoutFallback();
    void fullDecodeModeRejectsCorruptToo();   // A6:完整解码模式回退链
    void rejectsEmptyMissingZeroByteAndResourcePaths();
    void decodesQtResourceAndSearchPathVirtualDng();
    void readFrameScaledUsesHalfSizeAndPreservesDeepColor();
    void realRawPreviewOpensViaRegistry();    // 5DS CR2 回归(JANUS_REAL_RAW_DIR 门控)
};

void RawImageSourceTest::registersRawSource() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawSource"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList names = ctx.imageSources()->sourceNames();
    QVERIFY(names.contains(QStringLiteral("QtImageSource")));
    QVERIFY(names.contains(QStringLiteral("RawImageSource")));
    QVERIFY(names.indexOf(QStringLiteral("RawImageSource")) < names.indexOf(QStringLiteral("QtImageSource")));
    // 5DS CR2 回归:TIFF 容器 RAW 自带 TIFF 魔数,TiffImageSource 会按魔数
    // 认领且 open 仅读尺寸必成功——专用 RAW 源必须排在其前(RawImageSource.h
    // priority 注释),否则 registry 停止探测,RAW 永远轮不到。
    const int tiffIdx = names.indexOf(QStringLiteral("TiffImageSource"));
    if (tiffIdx >= 0)
        QVERIFY(names.indexOf(QStringLiteral("RawImageSource")) < tiffIdx);
}

void RawImageSourceTest::advertisesCommonRawExtensions() {
    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawExtensions"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList extensions = ctx.imageSources()->supportedExtensions();
    QVERIFY(extensions.contains(QStringLiteral("cr2")));
    QVERIFY(extensions.contains(QStringLiteral("nef")));
    QVERIFY(extensions.contains(QStringLiteral("arw")));
    QVERIFY(extensions.contains(QStringLiteral("dng")));
    QVERIFY(extensions.contains(QStringLiteral("rw2")));
}

void RawImageSourceTest::rejectsCorruptRawWithoutFallback() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = makeCorruptRaw(dir, QStringLiteral("broken.cr2"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawCorrupt"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QVERIFY(!ctx.imageSources()->open(path));
}

void RawImageSourceTest::rejectsCorruptRawWithTiffMagicWithoutFallback() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("broken.pef"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray payload = QByteArray::fromHex("49492A0008000000");
        QCOMPARE(file.write(payload), payload.size());
    }

    static QtMessageHandler prevHandler = nullptr;
    static QStringList tiffCriticals;
    tiffCriticals.clear();
    prevHandler = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& ctx, const QString& msg) {
        if (type >= QtCriticalMsg && ctx.category
            && QLatin1String(ctx.category).startsWith(QLatin1String("qt.imageformats.tiff"))) {
            tiffCriticals.append(msg);
        }
        if (prevHandler) prevHandler(type, ctx, msg);
    });
    const auto restoreHandler = qScopeGuard([] {
        qInstallMessageHandler(prevHandler);
        prevHandler = nullptr;
    });

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawTiffMagicCorrupt"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QVERIFY(!ctx.imageSources()->open(path));
    QVERIFY2(tiffCriticals.isEmpty(), qPrintable(tiffCriticals.join(QLatin1Char('\n'))));
}

// A6:perf/rawFullDecode=true 时注册完整解码模式,损坏文件在
// 完整解码 → 回退预览的全链路上仍被干净拒绝(不崩、不误开)。
// 合法 RAW 的全像素验证需真实样张,留人工验收。
void RawImageSourceTest::fullDecodeModeRejectsCorruptToo() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = makeCorruptRaw(dir, QStringLiteral("broken2.arw"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("RawFullDecode"));
    cfg.set(QStringLiteral("perf/rawFullDecode"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    QVERIFY(!ctx.imageSources()->open(path));
}

// 5DS CR2 真机回归(环境变量门控,与 H5b 同款):修复前 CR2 的 TIFF 魔数被
// TiffImageSource(优先级曾高于 RAW)抢单,open 仅读 IFD0 尺寸必成功 →
// registry 停止回退;readFrame 才撞旧式 JPEG-in-TIFF(libtiff 未配 OJPEG)
// 出空帧 → 看图通道恒黑。RAW 源提级后由 LibRaw 直取内嵌预览。逐张断言
// registry 能开且首帧非空。设 JANUS_REAL_RAW_DIR=<真RAW目录> 才跑。
void RawImageSourceTest::realRawPreviewOpensViaRegistry() {
    const QByteArray rawDir = qgetenv("JANUS_REAL_RAW_DIR");
    if (rawDir.isEmpty())
        QSKIP("设 JANUS_REAL_RAW_DIR=<真RAW目录> 后运行(样张见 raw.pixls.us CC0)");
    QDir dir(QString::fromLocal8Bit(rawDir));
    const QStringList raws = dir.entryList(
        {QStringLiteral("*.arw"), QStringLiteral("*.cr2"),
         QStringLiteral("*.nef"), QStringLiteral("*.dng")},
        QDir::Files, QDir::Name);
    QVERIFY2(!raws.isEmpty(), "目录内无 RAW 样张");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                          QStringLiteral("RawRealPreview"));
    // Codex 复审(中):显式钉死预览模式,不依赖默认值/残留配置。
    cfg.set(QStringLiteral("perf/rawFullDecode"), false);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    for (const QString& name : raws) {
        auto stream = ctx.imageSources()->open(dir.absoluteFilePath(name));
        QVERIFY2(stream != nullptr, qPrintable(name + QStringLiteral(" 打不开")));
        const QImage frame = stream->readFrame(0);
        QVERIFY2(!frame.isNull() && frame.width() > 0 && frame.height() > 0,
                 qPrintable(name + QStringLiteral(" 首帧为空")));
    }
}

void RawImageSourceTest::delayLoadsAndDecodesUnicodeSyntheticDng() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawDelayLoadUnicode"));
    cfg.set(QStringLiteral("perf/rawFullDecode"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();
    QVERIFY(ctx.imageSources()->supportedExtensions().contains(QStringLiteral("dng")));

    const QString pngPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("probe.png"));
    QImage pngImg(8, 8, QImage::Format_RGBA8888);
    pngImg.fill(Qt::green);
    QVERIFY(pngImg.save(pngPath, "PNG"));
    auto pngStream = ctx.imageSources()->open(pngPath);
    QVERIFY(pngStream != nullptr);
    QCOMPARE(pngStream->size(), QSize(8, 8));

#if defined(_MSC_VER)
    const auto loadedLibRawModule = []() -> HMODULE {
        for (const wchar_t* dll : {L"raw_r.dll", L"raw.dll", L"libraw_r.dll", L"libraw.dll"}) {
            if (HMODULE h = ::GetModuleHandleW(dll)) return h;
        }
        return nullptr;
    };
    QVERIFY2(loadedLibRawModule() == nullptr,
             "LibRaw DLL must remain unloaded during registration and non-RAW opens");
#endif

    QDir unicodeDir(tmp.path());
    const QString subDirName = QString::fromUtf8("\xE6\xB5\x8B\xE8\xAF\x95_RAW_\xE6\xA0\xB7\xE5\xBC\xA0");
    QVERIFY(unicodeDir.mkpath(subDirName));
    const QString dngPath = QDir(unicodeDir.filePath(subDirName))
                                .absoluteFilePath(QString::fromUtf8("\xE5\x90\x88\xE6\x88\x90_linear.dng"));

    QImage src(32, 24, QImage::Format_RGBA64);
    src.fill(QColor::fromRgba64(0x2000, 0x2000, 0x2000));
    for (int y = 0; y < 24; ++y) {
        for (int x = 16; x < 32; ++x) {
            src.setPixelColor(x, y, QColor::fromRgba64(0xA000, 0x9000, 0x8000));
        }
    }
    QVERIFY(test::writeLinearDng(dngPath, src));

    auto dngStream = ctx.imageSources()->open(dngPath);
    QVERIFY(dngStream != nullptr);
    const QImage frame = dngStream->readFrame(0);
    QCOMPARE(frame.size(), QSize(32, 24));
    QCOMPARE(frame.format(), QImage::Format_RGBA64);
    QVERIFY(frame.pixelColor(24, 12).green() > frame.pixelColor(8, 12).green());

#if defined(_MSC_VER)
    QVERIFY2(loadedLibRawModule() != nullptr,
             "LibRaw DLL should be delay-loaded upon first RAW open");
#endif

    const QImage developed = core::decodeRaw(dngPath, {}, false);
    QCOMPARE(developed.size(), QSize(32, 24));
    QCOMPARE(developed.format(), QImage::Format_RGBA64);
}

void RawImageSourceTest::rejectsEmptyMissingZeroByteAndResourcePaths() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString zeroByteDng = QDir(tmp.path()).absoluteFilePath(QStringLiteral("empty.dng"));
    {
        QFile f(zeroByteDng);
        QVERIFY(f.open(QIODevice::WriteOnly));
    }
    const QString missingDng = QDir(tmp.path()).absoluteFilePath(
        QString::fromUtf8("missing_\xE4\xB8\x8D\xE5\xAD\x98\xE5\x9C\xA8.dng"));
    const QString missingResDng = QStringLiteral(":/janus_test_nonexistent/fixture.dng");

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawBoundaryInputs"));
    cfg.set(QStringLiteral("perf/rawFullDecode"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    static QtMessageHandler prevWarnHandler = nullptr;
    static QStringList emptyOpenWarnings;
    emptyOpenWarnings.clear();
    prevWarnHandler = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& logCtx, const QString& msg) {
        if (type >= QtWarningMsg && msg.contains(QLatin1String("No file name specified"))) {
            emptyOpenWarnings.append(msg);
        }
        if (prevWarnHandler) prevWarnHandler(type, logCtx, msg);
    });
    const auto restoreWarnHandler = qScopeGuard([] {
        qInstallMessageHandler(prevWarnHandler);
        prevWarnHandler = nullptr;
    });

    QVERIFY(!ctx.imageSources()->open(QString()));
    QVERIFY(!ctx.imageSources()->open(missingDng));
    QVERIFY(!ctx.imageSources()->open(zeroByteDng));
    QVERIFY(!ctx.imageSources()->open(missingResDng));

    QVERIFY(core::decodeRaw(QString(), {}, false).isNull());
    QVERIFY(core::decodeRaw(missingDng, {}, false).isNull());
    QVERIFY(core::decodeRaw(zeroByteDng, {}, false).isNull());
    QVERIFY(core::decodeRaw(missingResDng, {}, false).isNull());
    QVERIFY2(emptyOpenWarnings.isEmpty(), qPrintable(emptyOpenWarnings.join(QLatin1Char('\n'))));
}

void RawImageSourceTest::decodesQtResourceAndSearchPathVirtualDng() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());

    const QString diskDngPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("sample.dng"));
    QImage src(32, 24, QImage::Format_RGBA64);
    src.fill(QColor::fromRgba64(0x1800, 0x1800, 0x1800));
    for (int y = 0; y < 24; ++y) {
        for (int x = 16; x < 32; ++x) {
            src.setPixelColor(x, y, QColor::fromRgba64(0xB000, 0x9800, 0x7800));
        }
    }
    QVERIFY(test::writeLinearDng(diskDngPath, src));

    QFile diskFile(diskDngPath);
    QVERIFY(diskFile.open(QIODevice::ReadOnly));
    const QByteArray validDngBytes = diskFile.readAll();
    QVERIFY(!validDngBytes.isEmpty());

    const QByteArray validRcc = makeSingleSampleDngRcc(validDngBytes);
    const QByteArray emptyRcc = makeSingleSampleDngRcc(QByteArray());
    const QByteArray corruptRcc = makeSingleSampleDngRcc(QByteArrayLiteral("not a valid dng payload"));

    const QString okRoot = QStringLiteral("/janus_raw_res_ok");
    const QString emptyRoot = QStringLiteral("/janus_raw_res_empty");
    const QString corruptRoot = QStringLiteral("/janus_raw_res_corrupt");

    QVERIFY(QResource::registerResource(reinterpret_cast<const uchar*>(validRcc.constData()), okRoot));
    const auto unregOk = qScopeGuard([&] {
        QResource::unregisterResource(reinterpret_cast<const uchar*>(validRcc.constData()), okRoot);
    });
    QVERIFY(QResource::registerResource(reinterpret_cast<const uchar*>(emptyRcc.constData()), emptyRoot));
    const auto unregEmpty = qScopeGuard([&] {
        QResource::unregisterResource(reinterpret_cast<const uchar*>(emptyRcc.constData()), emptyRoot);
    });
    QVERIFY(QResource::registerResource(reinterpret_cast<const uchar*>(corruptRcc.constData()), corruptRoot));
    const auto unregCorrupt = qScopeGuard([&] {
        QResource::unregisterResource(reinterpret_cast<const uchar*>(corruptRcc.constData()), corruptRoot);
    });

    QDir::setSearchPaths(QStringLiteral("janusrawdir"), {tmp.path()});
    QDir::setSearchPaths(QStringLiteral("janusrawres"), {QStringLiteral(":/janus_raw_res_ok")});
    const auto clearSearchPaths = qScopeGuard([] {
        QDir::setSearchPaths(QStringLiteral("janusrawdir"), {});
        QDir::setSearchPaths(QStringLiteral("janusrawres"), {});
    });

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawResourceAndSearchPath"));
    cfg.set(QStringLiteral("perf/rawFullDecode"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    const QStringList positiveVirtualPaths = {
        QStringLiteral(":/janus_raw_res_ok/sample.dng"),
        QStringLiteral("janusrawdir:sample.dng"),
        QStringLiteral("janusrawdir:/sample.dng"),
        QStringLiteral("janusrawres:sample.dng"),
    };
    for (const QString& vpath : positiveVirtualPaths) {
        auto stream = ctx.imageSources()->open(vpath);
        QVERIFY2(stream != nullptr, qPrintable(vpath));
        const QImage frame = stream->readFrame(0);
        QCOMPARE(frame.size(), QSize(32, 24));
        QCOMPARE(frame.format(), QImage::Format_RGBA64);
        QVERIFY(frame.pixelColor(24, 12).green() > frame.pixelColor(8, 12).green());

        const QImage developed = core::decodeRaw(vpath, {}, false);
        QCOMPARE(developed.size(), QSize(32, 24));
        QCOMPARE(developed.format(), QImage::Format_RGBA64);
    }

    const QStringList negativeVirtualPaths = {
        QStringLiteral(":/janus_raw_res_empty/sample.dng"),
        QStringLiteral(":/janus_raw_res_corrupt/sample.dng"),
        QStringLiteral("janusrawdir:nonexistent.dng"),
        QStringLiteral("janusrawres:nonexistent.dng"),
    };
    for (const QString& badPath : negativeVirtualPaths) {
        QVERIFY2(!ctx.imageSources()->open(badPath), qPrintable(badPath));
        QVERIFY2(core::decodeRaw(badPath, {}, false).isNull(), qPrintable(badPath));
    }
}

void RawImageSourceTest::readFrameScaledUsesHalfSizeAndPreservesDeepColor() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dngPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("scaled_probe.dng"));

    QImage src(64, 48, QImage::Format_RGBA64);
    src.fill(QColor::fromRgba64(0x1800, 0x1800, 0x1800));
    for (int y = 0; y < 48; ++y) {
        for (int x = 32; x < 64; ++x) {
            src.setPixelColor(x, y, QColor::fromRgba64(0xB000, 0xA000, 0x8000));
        }
    }
    QVERIFY(test::writeLinearDng(dngPath, src));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("RawScaledDecode"));
    cfg.set(QStringLiteral("perf/rawFullDecode"), true);
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    auto stream = ctx.imageSources()->open(dngPath);
    QVERIFY(stream != nullptr);
    QCOMPARE(stream->size(), QSize(64, 48));

    // FM-07: Linear DNG has no embedded thumb -> readFrameScaled automatically
    // falls back to LibRaw half_size=1 fast path and preserves 16-bit RGBA64.
    const QImage scaled = stream->readFrameScaled(0, QSize(24, 18));
    QCOMPARE(scaled.size(), QSize(24, 18));
    QCOMPARE(scaled.format(), QImage::Format_RGBA64);
    QVERIFY(scaled.pixelColor(18, 9).green() > scaled.pixelColor(4, 9).green());

    // Invalid frame index returns null cleanly; target >= full returns full 64x48.
    QVERIFY(stream->readFrameScaled(1, QSize(24, 18)).isNull());
    const QImage fullViaScaled = stream->readFrameScaled(0, QSize(128, 96));
    QCOMPARE(fullViaScaled.size(), QSize(64, 48));
    QCOMPARE(fullViaScaled.format(), QImage::Format_RGBA64);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    RawImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "RawImageSourceTest.moc"
