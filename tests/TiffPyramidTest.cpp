#include "TiffImageSource.h"
#include "janus/core/IImagePyramid.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/base/PerfTrace.h"
#include <tiffio.h>
#include <QtTest>
#include <QColorSpace>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QTransform>
#include <QtEndian>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <future>
#include <vector>

using namespace janus::core;
namespace {
struct Spec {
    int width = 37, height = 29, bits = 16, samples = 4, orientation = 1;
    bool tiled = true;
    int subfile = 0, constant = -1, alpha = EXTRASAMPLE_UNASSALPHA;
    QByteArray icc;
};
struct Channels { int r, g, b, a; };
Channels value(const Spec& s, int x, int y) {
    const int maximum = s.bits == 16 ? 65535 : 255;
    if (s.constant >= 0) return {s.constant, s.constant / 2, s.constant / 3, maximum};
    return {(x * 1031 + y * 211 + 93) % (maximum + 1),
            (x * 527 + y * 997 + 17) % (maximum + 1),
            (x * 23 + y * 937 + 51) % (maximum + 1),
            s.samples == 4 ? ((x + y) % 7) * maximum / 6 : maximum};
}
bool writeDirectory(TIFF* file, const Spec& s) {
    if (!TIFFSetField(file, TIFFTAG_IMAGEWIDTH, uint32_t(s.width))
        || !TIFFSetField(file, TIFFTAG_IMAGELENGTH, uint32_t(s.height))
        || !TIFFSetField(file, TIFFTAG_BITSPERSAMPLE, s.bits)
        || !TIFFSetField(file, TIFFTAG_SAMPLESPERPIXEL, s.samples)
        || !TIFFSetField(file, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT)
        || !TIFFSetField(file, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG)
        || !TIFFSetField(file, TIFFTAG_PHOTOMETRIC, s.samples == 1 ? PHOTOMETRIC_MINISBLACK : PHOTOMETRIC_RGB)
        || !TIFFSetField(file, TIFFTAG_ORIENTATION, s.orientation)
        || !TIFFSetField(file, TIFFTAG_SUBFILETYPE, uint32_t(s.subfile))
        || !TIFFSetField(file, TIFFTAG_COMPRESSION, COMPRESSION_LZW)) return false;
    if (s.samples == 4) {
        const uint16_t extra = uint16_t(s.alpha);
        if (!TIFFSetField(file, TIFFTAG_EXTRASAMPLES, 1, &extra)) return false;
    }
    if (!s.icc.isEmpty() && !TIFFSetField(file, TIFFTAG_ICCPROFILE, uint32_t(s.icc.size()), s.icc.constData())) return false;
    const int side = s.tiled ? 16 : s.width;
    const int rows = s.tiled ? 16 : 1;
    if (s.tiled) {
        if (!TIFFSetField(file, TIFFTAG_TILEWIDTH, side) || !TIFFSetField(file, TIFFTAG_TILELENGTH, rows)) return false;
    } else if (!TIFFSetField(file, TIFFTAG_ROWSPERSTRIP, 1)) return false;
    const int bytesPerPixel = s.samples * (s.bits / 8);
    std::vector<uchar> block(size_t(side) * rows * bytesPerPixel);
    for (int ty = 0; ty < s.height; ty += rows) for (int tx = 0; tx < s.width; tx += side) {
        std::fill(block.begin(), block.end(), 0);
        for (int y = 0; y < rows && ty + y < s.height; ++y) for (int x = 0; x < side && tx + x < s.width; ++x) {
            const auto p = value(s, tx + x, ty + y);
            const int samples[] = {p.r, p.g, p.b, p.a};
            uchar* out = block.data() + (size_t(y) * side + x) * bytesPerPixel;
            for (int c = 0; c < s.samples; ++c) {
                if (s.bits == 8) out[c] = uchar(samples[c]);
                else { const quint16 sample = quint16(samples[c]); std::memcpy(out + c * 2, &sample, 2); }
            }
        }
        if ((s.tiled ? TIFFWriteTile(file, block.data(), uint32_t(tx), uint32_t(ty), 0, 0)
                     : TIFFWriteScanline(file, block.data(), uint32_t(ty), 0)) < 0) return false;
    }
    return TIFFWriteDirectory(file) == 1;
}
QString makeFile(const QString& directory, const QString& name, const QList<Spec>& specs, int subIfds = 0, bool bigEndian = false) {
    const QString path = QDir(directory).filePath(name);
    const char* mode = bigEndian ? "wb" : "wl";
#ifdef Q_OS_WIN
    TIFF* file = TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), mode);
#else
    TIFF* file = TIFFOpen(path.toUtf8().constData(), mode);
#endif
    if (!file) return {};
    std::vector<uint64_t> offsets(size_t(subIfds), 0);
    bool success = !subIfds || TIFFSetField(file, TIFFTAG_SUBIFD, uint16_t(subIfds), offsets.data());
    for (const auto& spec : specs) if (success) success = writeDirectory(file, spec);
    TIFFClose(file);
    return success ? path : QString{};
}
QImage expected(const Spec& s) {
    const auto format = s.samples == 1 ? (s.bits == 16 ? QImage::Format_Grayscale16 : QImage::Format_Grayscale8)
                                     : (s.bits == 16 ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
    QImage image(s.width, s.height, format);
    for (int y = 0; y < s.height; ++y) for (int x = 0; x < s.width; ++x) {
        const auto p = value(s, x, y);
        if (s.samples == 1) {
            if (s.bits == 16) reinterpret_cast<quint16*>(image.scanLine(y))[x] = quint16(p.r);
            else image.scanLine(y)[x] = uchar(p.r);
        } else if (s.bits == 16) reinterpret_cast<QRgba64*>(image.scanLine(y))[x] = qRgba64(p.r, p.g, p.b, p.a);
        else reinterpret_cast<QRgb*>(image.scanLine(y))[x] = qRgba(p.r, p.g, p.b, p.a);
    }
    const QImage rotated = image.transformed(QTransform().rotate(90));
    switch (s.orientation) {
    case 2: return image.mirrored(true, false);
    case 3: return image.mirrored(true, true);
    case 4: return image.mirrored(false, true);
    case 5: return rotated.mirrored(true, false);
    case 6: return rotated;
    case 7: return rotated.mirrored(false, true);
    case 8: return image.transformed(QTransform().rotate(-90));
    default: return image;
    }
}
std::shared_ptr<const IImagePyramid> provider(const QString& path, int page = 0) {
    TiffImageSource source;
    auto stream = source.open(path);
    const auto* tiled = stream ? dynamic_cast<ITiledImageStream*>(stream.get()) : nullptr;
    // The returned provider must remain valid after this stream is destroyed.
    return tiled ? tiled->pyramid(page) : nullptr;
}
bool patchNextIfd(QFile& file, quint64 offset, quint32 next) {
    if (!file.seek(qint64(offset))) return false;
    const auto bytes = file.read(2);
    if (bytes.size() != 2) return false;
    const quint16 count = qFromLittleEndian<quint16>(bytes.constData());
    if (!file.seek(qint64(offset + 2 + quint64(count) * 12))) return false;
    const quint32 encoded = qToLittleEndian(next);
    return file.write(reinterpret_cast<const char*>(&encoded), 4) == 4;
}
bool convertSubArrayToChain(const QString& path, bool cycle, bool keepArray = false) {
#ifdef Q_OS_WIN
    TIFF* tiff = TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), "r");
#else
    TIFF* tiff = TIFFOpen(path.toUtf8().constData(), "r");
#endif
    if (!tiff) return false;
    const quint64 base = TIFFCurrentDirOffset(tiff);
    uint16_t count = 0; uint64_t* array = nullptr;
    if (!TIFFGetField(tiff, TIFFTAG_SUBIFD, &count, &array) || count != 2) { TIFFClose(tiff); return false; }
    const quint64 first = array[0], second = array[1];
    TIFFClose(tiff);
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite) || !file.seek(qint64(base))) return false;
    if (keepArray) return patchNextIfd(file, first, quint32(cycle ? first : second));
    auto bytes = file.read(2);
    if (bytes.size() != 2) return false;
    const int tags = qFromLittleEndian<quint16>(bytes.constData());
    bool found = false;
    for (int i = 0; i < tags; ++i) {
        const qint64 at = qint64(base) + 2 + i * 12;
        if (!file.seek(at)) return false;
        bytes = file.read(12);
        if (bytes.size() != 12) return false;
        if (qFromLittleEndian<quint16>(bytes.constData()) != TIFFTAG_SUBIFD) continue;
        qToLittleEndian<quint32>(1, bytes.data() + 4);
        qToLittleEndian<quint32>(quint32(first), bytes.data() + 8);
        if (!file.seek(at) || file.write(bytes) != 12) return false;
        found = true;
    }
    return found && patchNextIfd(file, first, quint32(cycle ? first : second));
}
QString makeGigabytePyramid(const QString& directory) {
    // Valid TIFF tiles may share offsets. Six native levels reuse a constant
    // physical tile: 8 GiB of full-resolution pixels needs < 1 MiB on disk.
    // This tests addressability and bounded decoding, not storage throughput.
    constexpr quint32 levels = 6, entries = 15, ifdBytes = 2 + entries * 12 + 4;
    constexpr quint32 tileSide = 256, tileBytes = tileSide * tileSide * 8;
    constexpr quint32 bitsAt = 8 + levels * ifdBytes, sampleAt = bitsAt + 8;
    quint32 arraysEnd = sampleAt + 8;
    quint32 offsetsAt[levels]{}, countsAt[levels]{};
    for (quint32 i = 0; i < levels; ++i) {
        const quint32 across = (32768U >> i) / tileSide, count = across * across;
        offsetsAt[i] = arraysEnd; arraysEnd += count * 4;
        countsAt[i] = arraysEnd; arraysEnd += count * 4;
    }
    QByteArray bytes(qsizetype(arraysEnd) + tileBytes, '\0');
    auto u16 = [&](quint32 at, quint16 value) { qToLittleEndian(value, bytes.data() + at); };
    auto u32 = [&](quint32 at, quint32 value) { qToLittleEndian(value, bytes.data() + at); };
    bytes[0] = bytes[1] = 'I'; u16(2, 42); u32(4, 8);
    for (quint32 c = 0; c < 4; ++c) { u16(bitsAt + c * 2, 16); u16(sampleAt + c * 2, SAMPLEFORMAT_UINT); }
    for (quint32 i = 0; i < levels; ++i) {
        const quint32 side = 32768U >> i, count = (side / tileSide) * (side / tileSide);
        quint32 at = 8 + i * ifdBytes; u16(at, entries); at += 2;
        auto tag = [&](quint16 key, quint16 type, quint32 length, quint32 value) {
            u16(at, key); u16(at + 2, type); u32(at + 4, length); u32(at + 8, value); at += 12;
        };
        tag(TIFFTAG_SUBFILETYPE, TIFF_LONG, 1, i ? FILETYPE_REDUCEDIMAGE : 0);
        tag(TIFFTAG_IMAGEWIDTH, TIFF_LONG, 1, side);
        tag(TIFFTAG_IMAGELENGTH, TIFF_LONG, 1, side);
        tag(TIFFTAG_BITSPERSAMPLE, TIFF_SHORT, 4, bitsAt);
        tag(TIFFTAG_COMPRESSION, TIFF_SHORT, 1, COMPRESSION_NONE);
        tag(TIFFTAG_PHOTOMETRIC, TIFF_SHORT, 1, PHOTOMETRIC_RGB);
        tag(TIFFTAG_ORIENTATION, TIFF_SHORT, 1, ORIENTATION_TOPLEFT);
        tag(TIFFTAG_SAMPLESPERPIXEL, TIFF_SHORT, 1, 4);
        tag(TIFFTAG_PLANARCONFIG, TIFF_SHORT, 1, PLANARCONFIG_CONTIG);
        tag(TIFFTAG_TILEWIDTH, TIFF_LONG, 1, tileSide);
        tag(TIFFTAG_TILELENGTH, TIFF_LONG, 1, tileSide);
        tag(TIFFTAG_TILEOFFSETS, TIFF_LONG, count, offsetsAt[i]);
        tag(TIFFTAG_TILEBYTECOUNTS, TIFF_LONG, count, countsAt[i]);
        tag(TIFFTAG_EXTRASAMPLES, TIFF_SHORT, 1, EXTRASAMPLE_UNASSALPHA);
        tag(TIFFTAG_SAMPLEFORMAT, TIFF_SHORT, 4, sampleAt);
        u32(at, i + 1 < levels ? 8 + (i + 1) * ifdBytes : 0);
        for (quint32 tile = 0; tile < count; ++tile) {
            u32(offsetsAt[i] + tile * 4, arraysEnd); u32(countsAt[i] + tile * 4, tileBytes);
        }
    }
    for (quint32 at = arraysEnd; at < quint32(bytes.size()); at += 8) {
        u16(at, 30000); u16(at + 2, 10000); u16(at + 4, 50000); u16(at + 6, 65535);
    }
    const QString path = QDir(directory).filePath(QStringLiteral("8gib-native-pyramid.tif"));
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() ? path : QString{};
}
} // namespace

class TiffPyramidTest : public QObject {
    Q_OBJECT
private slots:
    void nativeRegionsPreservePrecisionAndOrientation_data();
    void nativeRegionsPreservePrecisionAndOrientation();
    void subIfdLevelsAndIndependentPages();
    void reducedDirectoriesAreNotPages();
    void leadingReducedDirectoriesAndReducedOnlyFallback();
    void subIfdChainsAndCycles();
    void virtualAreaAndAlpha_data();
    void virtualAreaAndAlpha();
    void invalidRequestsAndFileChange();
    void concurrentReadsAndRunningCancellation();
    void waitingForDecodeBudgetCanBeCancelled();
    void unsupportedLayoutsKeepFullFramePath();
    void scaledReadUsesAdequateResolution();
    void gigabyteNativePyramidStaysBounded();
    void diagnosticsSeparateDirectoryDecodeAndScaling();
};

void TiffPyramidTest::diagnosticsSeparateDirectoryDecodeAndScaling() {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    Spec spec;
    const auto path = makeFile(directory.path(), QStringLiteral("phases.tif"), {spec});
    QVERIFY(!path.isEmpty());
    janus::base::PerfOptions options;
    options.outputDirectory = directory.filePath(QStringLiteral("trace"));
    options.sampleProcess = false;
    janus::base::PerfSession session(options);
    QVERIFY(session.started());
    const auto pyramid = provider(path);
    QVERIFY(pyramid);
    const auto native = pyramid->readRegion(0, QRect(7, 5, 19, 19));
    QCOMPARE(native, expected(spec).copy(QRect(7, 5, 19, 19)));
    QCOMPARE(pyramid->readRegion(0, QRect(7, 5, 19, 19)), native);
    const auto scaled = pyramid->readRegion(1, QRect(QPoint{}, pyramid->levelSizes()[1]));
    QVERIFY(!scaled.isNull());
    const auto report = session.stop();
    QVERIFY(report.complete);
    QVERIFY(!report.overflow);
    QCOMPARE(report.droppedEvents, quint64(0));
    QFile timeline(report.tracePath);
    QVERIFY(timeline.open(QIODevice::ReadOnly));
    const auto events = QJsonDocument::fromJson(timeline.readAll()).object().value(QStringLiteral("traceEvents")).toArray();
    QHash<QString, int> phases;
    for (const auto& item : events) {
        const auto event = item.toObject();
        if (event.value(QStringLiteral("ph")).toString() == QStringLiteral("X"))
            ++phases[event.value(QStringLiteral("name")).toString()];
    }
    QVERIFY(phases.value(QStringLiteral("tiff.file_open")) >= 4);
    QCOMPARE(phases.value(QStringLiteral("tiff.directory_select")), 3);
    QVERIFY(phases.value(QStringLiteral("tiff.directory_read")) >= 4);
    QVERIFY(phases.value(QStringLiteral("tiff.native_tile_decode")) >= 8);
    QCOMPARE(phases.value(QStringLiteral("tiff.native_pixel_convert")), 8);
    QVERIFY(phases.value(QStringLiteral("tiff.scale_accumulate")) > 0);
    QCOMPARE(phases.value(QStringLiteral("tiff.scale_finalize")), 1);
}

void TiffPyramidTest::nativeRegionsPreservePrecisionAndOrientation_data() {
    QTest::addColumn<int>("bits"); QTest::addColumn<int>("samples"); QTest::addColumn<int>("orientation");
    for (int bits : {8, 16}) for (int samples : {1, 3, 4}) for (int orientation = 1; orientation <= 8; ++orientation)
        QTest::newRow(qPrintable(QStringLiteral("%1bit-%2ch-orient%3").arg(bits).arg(samples).arg(orientation))) << bits << samples << orientation;
}
void TiffPyramidTest::nativeRegionsPreservePrecisionAndOrientation() {
    QFETCH(int, bits); QFETCH(int, samples); QFETCH(int, orientation);
    QTemporaryDir dir; QVERIFY(dir.isValid());
    Spec spec; spec.bits = bits; spec.samples = samples; spec.orientation = orientation;
    const auto pyramid = provider(makeFile(dir.path(), QStringLiteral("native.tif"), {spec}, 0, bits == 16));
    QVERIFY(pyramid);
    const QImage reference = expected(spec);
    QCOMPARE(pyramid->levelSizes().front(), reference.size());
    const QRect region(7, 5, 19, 19); // Crosses both physical tile boundaries.
    const QImage tile = pyramid->readRegion(0, region);
    QCOMPARE(tile.format(), reference.format());
    QCOMPARE(tile, reference.copy(region));
    QCOMPARE(pyramid->readRegion(0, reference.rect()), reference);
}
void TiffPyramidTest::subIfdLevelsAndIndependentPages() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    Spec base; base.width = 64; base.height = 48; base.icc = QColorSpace(QColorSpace::AdobeRgb).iccProfile();
    Spec half = base; half.width = 32; half.height = 24; half.constant = 42000; half.icc.clear();
    Spec small = half; small.width = 16; small.height = 12; small.constant = 16000;
    Spec second; second.width = 21; second.height = 31;
    const QString path = makeFile(dir.path(), QStringLiteral("sub-pages.tif"), {base, half, small, second}, 2);
    QVERIFY(!path.isEmpty());
    TiffImageSource source; auto stream = source.open(path); QVERIFY(stream);
    QCOMPARE(stream->frameCount(), 2);
    const auto* tiled = dynamic_cast<ITiledImageStream*>(stream.get()); QVERIFY(tiled);
    const auto pyramid = tiled->pyramid(0); QVERIFY(pyramid);
    const int level = pyramid->levelSizes().indexOf(QSize(32, 24)); QVERIFY(level >= 0);
    const QImage tile = pyramid->readRegion(level, QRect(0, 0, 32, 24));
    QCOMPARE(tile.pixelColor(9, 9).rgba64().red(), quint16(42000));
    QCOMPARE(tile.colorSpace(), QColorSpace(QColorSpace::AdobeRgb));
    QCOMPARE(tiled->pyramid(1)->levelSizes().front(), QSize(21, 31));
    QCOMPARE(stream->readFrame(1), expected(second));
    QVERIFY(!tiled->pyramid(2));
}
void TiffPyramidTest::reducedDirectoriesAreNotPages() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    Spec base; base.width = 65; base.height = 49;
    Spec reduced = base; reduced.width = 33; reduced.height = 25; reduced.subfile = FILETYPE_REDUCEDIMAGE; reduced.constant = 50000;
    Spec next; next.width = 13; next.height = 27;
    TiffImageSource source;
    auto stream = source.open(makeFile(dir.path(), QStringLiteral("reduced.tif"), {base, reduced, next}));
    QVERIFY(stream); QCOMPARE(stream->frameCount(), 2);
    const auto* tiled = dynamic_cast<ITiledImageStream*>(stream.get()); QVERIFY(tiled);
    const auto pyramid = tiled->pyramid(0); QVERIFY(pyramid);
    const int level = pyramid->levelSizes().indexOf(QSize(33, 25)); QVERIFY(level >= 0);
    QCOMPARE(pyramid->readRegion(level, QRect(0, 0, 33, 25)).pixelColor(0, 0).rgba64().red(), quint16(50000));
    QCOMPARE(stream->readFrame(1), expected(next));
}
void TiffPyramidTest::leadingReducedDirectoriesAndReducedOnlyFallback() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    Spec base; base.width = 64; base.height = 48;
    Spec reduced = base; reduced.width = 32; reduced.height = 24;
    reduced.subfile = FILETYPE_REDUCEDIMAGE; reduced.constant = 49000;
    TiffImageSource source;
    auto stream = source.open(makeFile(dir.path(), QStringLiteral("leading-reduced.tif"), {reduced, base}));
    QVERIFY(stream); QCOMPARE(stream->frameCount(), 1); QCOMPARE(stream->size(), QSize(64, 48));
    QCOMPARE(stream->readFrame(0), expected(base));
    const auto* tiled = dynamic_cast<ITiledImageStream*>(stream.get()); QVERIFY(tiled);
    const auto pyramid = tiled->pyramid(0); QVERIFY(pyramid);
    const int half = pyramid->levelSizes().indexOf(QSize(32, 24)); QVERIFY(half >= 0);
    QCOMPARE(pyramid->readRegion(half, QRect(0, 0, 32, 24)), expected(reduced));
    auto alone = source.open(makeFile(dir.path(), QStringLiteral("reduced-only.tif"), {reduced}));
    QVERIFY(alone); QCOMPARE(alone->frameCount(), 1); QCOMPARE(alone->readFrame(0), expected(reduced));
    base.subfile = FILETYPE_REDUCEDIMAGE;
    auto allReduced = source.open(makeFile(dir.path(), QStringLiteral("all-reduced.tif"), {reduced, base}));
    QVERIFY(allReduced); QCOMPARE(allReduced->frameCount(), 1);
    QCOMPARE(allReduced->size(), QSize(64, 48)); QCOMPARE(allReduced->readFrame(0), expected(base));
}
void TiffPyramidTest::subIfdChainsAndCycles() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    Spec base; base.width = 64; base.height = 48;
    Spec half = base; half.width = 32; half.height = 24;
    Spec small = half; small.width = 16; small.height = 12; small.constant = 24000;
    const QString good = makeFile(dir.path(), QStringLiteral("chain.tif"), {base, half, small}, 2);
    QVERIFY(convertSubArrayToChain(good, false));
    const auto pyramid = provider(good); QVERIFY(pyramid);
    const int level = pyramid->levelSizes().indexOf(QSize(16, 12)); QVERIFY(level >= 0);
    QCOMPARE(pyramid->readRegion(level, QRect(0, 0, 16, 12)).pixelColor(0, 0).rgba64().red(), quint16(24000));
    const QString mixed = makeFile(dir.path(), QStringLiteral("array-and-chain.tif"), {base, half, small}, 2);
    QVERIFY(convertSubArrayToChain(mixed, false, true));
    const auto overlap = provider(mixed); QVERIFY(overlap);
    const int mixedLevel = overlap->levelSizes().indexOf(QSize(16, 12)); QVERIFY(mixedLevel >= 0);
    QCOMPARE(overlap->readRegion(mixedLevel, QRect(0, 0, 16, 12)), expected(small));
    const QString bad = makeFile(dir.path(), QStringLiteral("cycle.tif"), {base, half, small}, 2);
    QVERIFY(convertSubArrayToChain(bad, true));
    TiffImageSource source; QVERIFY(!source.open(bad));
    const QString mainCycle = makeFile(dir.path(), QStringLiteral("main-cycle.tif"), {base});
    QFile cyclicFile(mainCycle); QVERIFY(cyclicFile.open(QIODevice::ReadWrite));
    const QByteArray header = cyclicFile.read(8); QCOMPARE(header.size(), 8);
    const quint32 first = qFromLittleEndian<quint32>(header.constData() + 4);
    QVERIFY(patchNextIfd(cyclicFile, first, first)); cyclicFile.close();
    QVERIFY(!source.open(mainCycle));
}
void TiffPyramidTest::virtualAreaAndAlpha_data() {
    QTest::addColumn<int>("bits");
    QTest::newRow("8-bit") << 8; QTest::newRow("16-bit") << 16;
}
void TiffPyramidTest::virtualAreaAndAlpha() {
    QFETCH(int, bits);
    QTemporaryDir dir; QVERIFY(dir.isValid());
    Spec spec; spec.bits = bits;
    const auto pyramid = provider(makeFile(dir.path(), QStringLiteral("area.tif"), {spec})); QVERIFY(pyramid);
    const QSize target = pyramid->levelSizes()[1]; QCOMPARE(target, QSize(19, 15));
    const QImage whole = pyramid->readRegion(1, QRect(QPoint{}, target)); QVERIFY(!whole.isNull());
    const QRect part(7, 2, 9, 11);
    QCOMPARE(pyramid->readRegion(1, part), whole.copy(part));
    const int maximum = bits == 16 ? 65535 : 255;
    for (int dy = 0; dy < target.height(); ++dy) for (int dx = 0; dx < target.width(); ++dx) {
        long double weight = 0, a = 0, r = 0, g = 0, b = 0;
        const long double left = (long double)dx * spec.width / target.width();
        const long double right = (long double)(dx + 1) * spec.width / target.width();
        const long double top = (long double)dy * spec.height / target.height();
        const long double bottom = (long double)(dy + 1) * spec.height / target.height();
        for (int y = int(std::floor(top)); y < int(std::ceil(bottom)); ++y)
            for (int x = int(std::floor(left)); x < int(std::ceil(right)); ++x) {
                const auto p = value(spec, x, y);
                const long double w = (std::min(right, (long double)(x + 1)) - std::max(left, (long double)x))
                    * (std::min(bottom, (long double)(y + 1)) - std::max(top, (long double)y));
                weight += w; a += p.a * w;
                r += (long double)p.r * p.a * w;
                g += (long double)p.g * p.a * w;
                b += (long double)p.b * p.a * w;
            }
        const auto color = whole.pixelColor(dx, dy).rgba64();
        const int factor = bits == 16 ? 1 : 257;
        const int expectedAlpha = int(std::lround(a / weight));
        QVERIFY(std::abs(int(color.alpha()) / factor - expectedAlpha) <= 1);
        const long double colors[] = {r, g, b}; const int got[] = {color.red() / factor, color.green() / factor, color.blue() / factor};
        for (int c = 0; c < 3; ++c) {
            const int wanted = a > 0 && expectedAlpha > 0 ? int(std::lround(colors[c] / a)) : 0;
            QVERIFY2(wanted >= 0 && wanted <= maximum && std::abs(got[c] - wanted) <= 1, "Virtual levels must average premultiplied color on the global pixel grid");
        }
    }
}
void TiffPyramidTest::invalidRequestsAndFileChange() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString path = makeFile(dir.path(), QStringLiteral("limits.tif"), {Spec{}});
    const auto pyramid = provider(path); QVERIFY(pyramid);
    QVERIFY(pyramid->readRegion(-1, QRect(0, 0, 1, 1)).isNull());
    QVERIFY(pyramid->readRegion(pyramid->levelSizes().size(), QRect(0, 0, 1, 1)).isNull());
    for (const auto& region : {QRect{}, QRect(-1, 0, 2, 2), QRect(0, 0, 513, 1), QRect(36, 28, 2, 2)})
        QVERIFY(pyramid->readRegion(0, region).isNull());
    std::atomic_bool cancel{true}; QVERIFY(pyramid->readRegion(0, QRect(0, 0, 1, 1), &cancel).isNull());
    QVERIFY(!pyramid->readRegion(0, QRect(0, 0, 1, 1)).isNull());
    QFile changed(path); QVERIFY(changed.open(QIODevice::Append)); QCOMPARE(changed.write("x", 1), 1); changed.close();
    QVERIFY(pyramid->readRegion(0, QRect(0, 0, 1, 1)).isNull());
}
void TiffPyramidTest::concurrentReadsAndRunningCancellation() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const auto pyramid = provider(makeFile(dir.path(), QStringLiteral("threads.tif"), {Spec{}})); QVERIFY(pyramid);
    const QImage reference = expected(Spec{});
    std::vector<std::future<QImage>> jobs;
    for (int i = 0; i < 4; ++i) jobs.push_back(std::async(std::launch::async, [pyramid, i] { return pyramid->readRegion(0, QRect(i, i, 19, 19)); }));
    for (int i = 0; i < 4; ++i) QCOMPARE(jobs[size_t(i)].get(), reference.copy(i, i, 19, 19));
    Spec large; large.width = large.height = 2048; large.constant = 44000;
    const auto slow = provider(makeFile(dir.path(), QStringLiteral("cancel.tif"), {large})); QVERIFY(slow);
    std::atomic_bool cancel{false};
    auto running = std::async(std::launch::async, [&] { return slow->readRegion(slow->levelSizes().size() - 1, QRect(0, 0, 1, 1), &cancel); });
    QTest::qSleep(5); cancel.store(true);
    QVERIFY(running.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
    QVERIFY(running.get().isNull());
    QVERIFY(!slow->readRegion(0, QRect(0, 0, 16, 16)).isNull());
}
void TiffPyramidTest::waitingForDecodeBudgetCanBeCancelled() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const auto pyramid = provider(makeFile(dir.path(), QStringLiteral("budget-cancel.tif"), {Spec{}})); QVERIFY(pyramid);
    std::promise<void> releasePromise;
    const auto release = releasePromise.get_future().share();
    std::atomic_int held{0};
    std::vector<std::future<void>> holders;
    // Destruction releases holders even if launching a subsequent job throws.
    struct ReleaseGuard {
        std::promise<void>& promise; bool released = false;
        void unblock() { if (!released) { promise.set_value(); released = true; } }
        ~ReleaseGuard() { unblock(); }
    } guard{releasePromise};
    const int limit = janus::base::heavyWorkLimit();
    for (int i = 0; i < limit; ++i) holders.push_back(std::async(std::launch::async, [&] {
        janus::base::HeavyWorkPermit permit;
        held.fetch_add(1); release.wait();
    }));
    QElapsedTimer timer; timer.start();
    while (held.load() < limit && timer.elapsed() < 2000) QTest::qSleep(1);
    const bool allHeld = held.load() == limit;
    std::atomic_bool cancel{false}, entered{false};
    auto waiting = std::async(std::launch::async, [&] {
        entered.store(true);
        return pyramid->readRegion(0, QRect(0, 0, 16, 16), &cancel);
    });
    timer.restart();
    while (!entered.load() && timer.elapsed() < 2000) QTest::qSleep(1);
    QTest::qSleep(75); cancel.store(true);
    const bool cancelledBeforeRelease = waiting.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    // Always release and join before any test assertion. A broken waiting
    // implementation then fails promptly instead of hanging the test process.
    guard.unblock();
    for (auto& holder : holders) holder.get();
    const QImage result = waiting.get();
    QVERIFY(allHeld); QVERIFY(entered.load()); QVERIFY(cancelledBeforeRelease); QVERIFY(result.isNull());
    QVERIFY(!pyramid->readRegion(0, QRect(0, 0, 16, 16)).isNull());
}
void TiffPyramidTest::unsupportedLayoutsKeepFullFramePath() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    Spec stripped; stripped.tiled = false;
    const QString path = makeFile(dir.path(), QStringLiteral("stripped.tif"), {stripped});
    TiffImageSource source; auto stream = source.open(path); QVERIFY(stream);
    const auto* tiled = dynamic_cast<ITiledImageStream*>(stream.get()); QVERIFY(tiled);
    QVERIFY(!tiled->pyramid(0)); QCOMPARE(stream->readFrame(0), expected(stripped));
    Spec associated; associated.alpha = EXTRASAMPLE_ASSOCALPHA;
    QVERIFY(!provider(makeFile(dir.path(), QStringLiteral("associated.tif"), {associated})));
    const QString huge = QFINDTESTDATA("fixtures/float-tiff/f32_gray_hugetile.tif"); QVERIFY(!huge.isEmpty());
    auto oversized = source.open(huge); QVERIFY(oversized);
    QVERIFY(!dynamic_cast<ITiledImageStream*>(oversized.get())->pyramid(0));
    QVERIFY(oversized->readFrame(0).isNull());
}
void TiffPyramidTest::scaledReadUsesAdequateResolution() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    Spec spec; spec.width = 73; spec.height = 59;
    TiffImageSource source; auto stream = source.open(makeFile(dir.path(), QStringLiteral("scaled.tif"), {spec})); QVERIFY(stream);
    const auto* tiled = dynamic_cast<ITiledImageStream*>(stream.get()); QVERIFY(tiled);
    const auto pyramid = tiled->pyramid(0); QVERIFY(pyramid);
    const QImage half = pyramid->readRegion(1, QRect(QPoint{}, pyramid->levelSizes()[1]));
    const QSize wanted = QSize(spec.width, spec.height).scaled(QSize(36, 30), Qt::KeepAspectRatio);
    QCOMPARE(stream->readFrameScaled(0, QSize(36, 30)), half.scaled(wanted, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    QCOMPARE(stream->readFrameScaled(0, QSize(100, 100)), expected(spec));
}
void TiffPyramidTest::gigabyteNativePyramidStaysBounded() {
    QTemporaryDir dir; QVERIFY(dir.isValid());
    const QString path = makeGigabytePyramid(dir.path()); QVERIFY(!path.isEmpty());
    QVERIFY(QFileInfo(path).size() < 1024 * 1024);
    QElapsedTimer elapsed; elapsed.start();
    TiffImageSource source; auto stream = source.open(path); QVERIFY(stream);
    QCOMPARE(stream->frameCount(), 1); QCOMPARE(stream->size(), QSize(32768, 32768));
    const auto* tiled = dynamic_cast<ITiledImageStream*>(stream.get()); QVERIFY(tiled);
    const auto pyramid = tiled->pyramid(0); QVERIFY(pyramid);
    // The ordinary edit path must retain its allocation limit.
    QVERIFY(stream->readFrame(0).isNull());
    const QImage preview = pyramidPreview(pyramid);
    QCOMPARE(preview.size(), QSize(1024, 1024));
    QCOMPARE(preview.format(), QImage::Format_RGBA64);
    const QRgba64 color = qRgba64(30000, 10000, 50000, 65535);
    QCOMPARE(preview.pixelColor(17, 31).rgba64(), color);
    const QImage region = pyramid->readRegion(0, QRect(32511, 32509, 257, 259));
    QCOMPARE(region.size(), QSize(257, 259));
    QCOMPARE(region.pixelColor(256, 258).rgba64(), color);
    qInfo() << "Native pyramid: 1073.7 MP / 8 GiB logical;" << QFileInfo(path).size()
            << "physical bytes; index + bounded preview + region" << elapsed.elapsed() << "ms";
    // An explicit smoke directory retains the fixture for host/UI memory QA.
    const QString smoke = qEnvironmentVariable("JANUS_TIFF_SMOKE_DIR");
    if (!smoke.isEmpty()) {
        QVERIFY(QDir().mkpath(smoke));
        const QString retained = QDir(smoke).filePath(QFileInfo(path).fileName());
        if (!QFile::exists(retained)) QVERIFY(QFile::copy(path, retained));
        qInfo().noquote() << "Retained TIFF smoke fixture:" << QDir::toNativeSeparators(retained);
    }
}

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(TiffPyramid, TiffPyramidTest)
#include "TiffPyramidTest.moc"
