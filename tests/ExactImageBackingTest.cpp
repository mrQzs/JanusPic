#include "janus/core/ExactImageBacking.h"

#include <QColorSpace>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <future>
#include <limits>
#include <thread>

using Backing = janus::core::ExactImageBacking;
using Error = Backing::Error;

namespace {
QImage pixels(QSize size, QImage::Format format) {
    QImage image(size, format);
    if (image.isNull()) return image;
    for (qsizetype i = 0; i < image.sizeInBytes(); ++i)
        image.bits()[i] = uchar((quint64(i) * 73 + quint64(i / 7) * 19 + 11) % 256);
    if (format == QImage::Format_Mono || format == QImage::Format_MonoLSB)
        image.setColorTable({qRgba(7, 9, 11, 0), qRgba(99, 111, 151, 177)});
    else if (format == QImage::Format_Indexed8) {
        QList<QRgb> table;
        for (int i = 0; i < 256; ++i) table.append(qRgba(i, 255 - i, i / 2, i));
        image.setColorTable(table);
    }
    image.setDotsPerMeterX(3780); image.setDotsPerMeterY(4724);
    image.setDevicePixelRatio(1.75); image.setOffset(QPoint(-17, 29));
    image.setText(QStringLiteral("Description"), QStringLiteral("精确 source\nα透明"));
    image.setText(QStringLiteral("键✓"), QStringLiteral("value\twith spaces"));
    image.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
    return image;
}
bool sameAttributes(const QImage& a, const QImage& b) {
    const auto keys = a.textKeys();
    return a.format() == b.format() && a.colorSpace() == b.colorSpace()
        && a.colorSpace().iccProfile() == b.colorSpace().iccProfile()
        && a.dotsPerMeterX() == b.dotsPerMeterX() && a.dotsPerMeterY() == b.dotsPerMeterY()
        && a.devicePixelRatio() == b.devicePixelRatio() && a.offset() == b.offset()
        && a.colorTable() == b.colorTable() && a.textKeys() == b.textKeys()
        && std::all_of(keys.cbegin(), keys.cend(), [&](const QString& key) {
            return a.text(key) == b.text(key);
        });
}
bool sameBytes(const QImage& a, const QImage& b) {
    return a.size() == b.size() && a.bytesPerLine() == b.bytesPerLine()
        && a.sizeInBytes() == b.sizeInBytes()
        && std::memcmp(a.constBits(), b.constBits(), size_t(a.sizeInBytes())) == 0;
}
Backing::CreateOptions in(const QTemporaryDir& directory) {
    Backing::CreateOptions options;
    options.directory = directory.path();
    return options;
}
void corruptByte(const QString& path, qint64 position) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadWrite));
    QVERIFY(file.seek(position));
    const QByteArray before = file.read(1);
    QCOMPARE(before.size(), 1);
    QVERIFY(file.seek(position));
    const char changed = char(uchar(before[0]) ^ 0x35);
    QCOMPARE(file.write(&changed, 1), qint64(1));
    QVERIFY(file.flush());
}
} // namespace

class ExactImageBackingTest : public QObject {
    Q_OBJECT
private slots:
    void allQtFormatsRoundTrip_data() {
        QTest::addColumn<int>("format");
        for (int value = QImage::Format_Mono; value < QImage::NImageFormats; ++value)
            QTest::newRow(qPrintable(QString::number(value))) << value;
    }
    void allQtFormatsRoundTrip() {
        QFETCH(int, format);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QImage source = pixels({519, 37}, QImage::Format(format));
        QVERIFY(!source.isNull());
        const auto key = source.cacheKey();
        const uchar* data = source.constBits();
        const auto created = Backing::create(source, in(directory));
        QVERIFY2(created.succeeded(), qPrintable(created.message));
        const auto& descriptor = created.backing->descriptor();
        QVERIFY(descriptor.isValid());
        QCOMPARE(descriptor.size, source.size());
        QCOMPARE(descriptor.format, source.format());
        QCOMPARE(descriptor.bytesPerLine, source.bytesPerLine());
        QCOMPARE(descriptor.pixelBytes, source.sizeInBytes());
        const auto restored = created.backing->materialize();
        QVERIFY2(restored.succeeded(), qPrintable(restored.message));
        QVERIFY(sameBytes(source, restored.image));
        QVERIFY(sameAttributes(source, restored.image));
        QCOMPARE(restored.pixelBytesRead, source.sizeInBytes());
        QCOMPARE(source.cacheKey(), key);
        QCOMPARE(source.constBits(), data);
        const QRect region(7, 3, 509, 29); // unaligned mono, spans multiple payload blocks
        const auto cropped = created.backing->readRegion(region);
        QVERIFY2(cropped.succeeded(), qPrintable(cropped.message));
        QCOMPARE(cropped.image.size(), region.size());
        QVERIFY(sameAttributes(source, cropped.image));
        const int bits = source.depth();
        for (int y = 0; y < region.height(); ++y) {
            if (bits == 1) {
                for (int x = 0; x < region.width(); ++x)
                    QCOMPARE(cropped.image.pixelIndex(x, y), source.pixelIndex(region.x() + x, region.y() + y));
                const int tail = region.width() % 8;
                const uchar last = cropped.image.constScanLine(y)[region.width() / 8];
                if (tail) QVERIFY((last & (format == QImage::Format_MonoLSB
                    ? uchar(0xffu << tail) : uchar((1u << (8 - tail)) - 1))) == 0);
            } else {
                QCOMPARE(std::memcmp(cropped.image.constScanLine(y),
                    source.constScanLine(y + region.y()) + region.x() * (bits / 8),
                    size_t(region.width()) * (bits / 8)), 0);
            }
            const int used = (region.width() * bits + 7) / 8;
            for (qsizetype b = used; b < cropped.image.bytesPerLine(); ++b)
                QCOMPARE(cropped.image.constScanLine(y)[b], uchar(0));
        }
    }
    void customStrideAndSourceLifetime() {
        QTemporaryDir directory;
        constexpr int width = 17, height = 5, stride = 96;
        QByteArray storage(stride * height, '\0');
        for (int i = 0; i < storage.size(); ++i) storage[i] = char(i * 37);
        QImage source(reinterpret_cast<uchar*>(storage.data()), width, height, stride, QImage::Format_RGBA8888);
        source.setOffset({21, -4});
        const QByteArray expected = storage;
        auto created = Backing::create(source, in(directory));
        QVERIFY(created.succeeded());
        source = {};
        storage.fill('x'); // independent exact copy, not a source memory lease
        const QString path = created.backing->filePath();
        QVERIFY(QFileInfo::exists(path));
        auto sharedOwner = created.backing;
        created.backing.reset();
        QVERIFY(QFileInfo::exists(path));
        auto restored = sharedOwner->materialize();
        QVERIFY(restored.succeeded());
        QCOMPARE(restored.image.bytesPerLine(), qsizetype(stride));
        QCOMPARE(restored.image.sizeInBytes(), qsizetype(expected.size()));
        QCOMPARE(std::memcmp(restored.image.constBits(), expected.constData(), size_t(expected.size())), 0);
        QCOMPARE(restored.image.offset(), QPoint(21, -4));
        sharedOwner.reset();
        QVERIFY(!QFileInfo::exists(path));
        QCOMPARE(std::memcmp(restored.image.constBits(), expected.constData(), size_t(expected.size())), 0);
        restored.image.setPixelColor(0, 0, Qt::red); // returned memory is writable and self-owned
        QCOMPARE(restored.image.pixelColor(0, 0), QColor(Qt::red));
    }
    void invalidAndCustomColorSpaces() {
        QTemporaryDir directory;
        auto source = pixels({20, 12}, QImage::Format_RGBA64);
        for (const QColorSpace space : {QColorSpace{}, QColorSpace(QColorSpace::Primaries::AdobeRgb,
                QColorSpace::TransferFunction::Gamma, 1.7f)}) {
            source.setColorSpace(space);
            const auto created = Backing::create(source, in(directory));
            QVERIFY(created.succeeded());
            const auto restored = created.backing->materialize();
            QVERIFY(restored.succeeded());
            QCOMPARE(restored.image.colorSpace().isValid(), space.isValid());
            QCOMPARE(restored.image.colorSpace(), space);
            QCOMPARE(restored.image.colorSpace().iccProfile(), space.iccProfile());
        }
    }
    void exactIntegerAndFloatingCodeValues() {
        QTemporaryDir directory;
        QImage integer(65536, 1, QImage::Format_RGBA64);
        auto* values = reinterpret_cast<QRgba64*>(integer.bits());
        for (int i = 0; i < 65536; ++i)
            values[i] = QRgba64::fromRgba64(quint16(i), quint16(65535 - i), quint16(i ^ 0x55aa),
                                           i % 2 ? quint16(i) : 0); // hidden RGB remains exact
        auto created = Backing::create(integer, in(directory));
        QVERIFY(created.succeeded());
        auto restored = created.backing->materialize();
        QVERIFY(restored.succeeded()); QVERIFY(sameBytes(integer, restored.image));
        QImage floating(2, 1, QImage::Format_RGBA32FPx4);
        const quint32 codes[] = {0x80000000, 0x3fa00000, 0xc0200000, 0x7fc12345,
                                 0x7f800000, 0xff800000, 0x00000001, 0x3f800000};
        std::memcpy(floating.bits(), codes, sizeof codes);
        created = Backing::create(floating, in(directory));
        QVERIFY(created.succeeded()); restored = created.backing->materialize();
        QVERIFY(restored.succeeded()); QVERIFY(sameBytes(floating, restored.image));
        QImage half(2, 1, QImage::Format_RGBA16FPx4);
        const quint16 halfCodes[] = {0x8000, 0x3d00, 0xc100, 0x7e55, 0x7c00, 0xfc00, 0x0001, 0x3c00};
        std::memcpy(half.bits(), halfCodes, sizeof halfCodes);
        created = Backing::create(half, in(directory));
        QVERIFY(created.succeeded()); restored = created.backing->materialize();
        QVERIFY(restored.succeeded()); QVERIFY(sameBytes(half, restored.image));
    }
    void regionReadsOnlyTouchedBlocksAndCanRunConcurrently() {
        QTemporaryDir directory;
        const auto source = pixels({8192, 512}, QImage::Format_RGBA64);
        auto created = Backing::create(source, in(directory));
        QVERIFY(created.succeeded());
        const auto backing = created.backing;
        const QRect region(8180, 300, 12, 3); // each source row is exactly a 64KiB chunk
        auto a = std::async(std::launch::async, [backing, region] { return backing->readRegion(region); });
        auto b = std::async(std::launch::async, [backing] { return backing->readRegion({2, 10, 3, 4}); });
        const auto first = a.get(); const auto second = b.get();
        QVERIFY(first.succeeded()); QVERIFY(second.succeeded());
        QCOMPARE(first.pixelBytesRead, qint64(3 * 64 * 1024));
        QCOMPARE(second.pixelBytesRead, qint64(4 * 64 * 1024));
        QVERIFY(first.pixelBytesRead < source.sizeInBytes() / 100);
        for (int y = 0; y < region.height(); ++y)
            QCOMPARE(std::memcmp(first.image.constScanLine(y), source.constScanLine(region.y() + y)
                + region.x() * 8, size_t(region.width()) * 8), 0);
        // An unrelated chunk is neither read nor needed by this ROI.
        const qint64 payload = backing->storedBytes() - backing->descriptor().pixelBytes;
        corruptByte(backing->filePath(), payload + 1);
        QVERIFY(backing->readRegion(region).succeeded());
        QCOMPARE(backing->materialize().error, Error::Corrupt);
        corruptByte(backing->filePath(), payload + qint64(region.y()) * source.bytesPerLine() + region.x() * 8);
        QCOMPARE(backing->readRegion(region).error, Error::Corrupt);
    }
    void originalFileIsNotARecoveryDependency() {
        QTemporaryDir directory;
        const QString original = directory.filePath(QStringLiteral("original.png"));
        QImage source = pixels({51, 21}, QImage::Format_RGBA8888);
        QVERIFY(source.save(original));
        auto created = Backing::create(source, in(directory));
        QVERIFY(created.succeeded());
        QVERIFY(QFile::remove(original));
        QFile replacement(original);
        QVERIFY(replacement.open(QIODevice::WriteOnly));
        QCOMPARE(replacement.write("not the original"), qint64(16));
        replacement.close();
        const auto restored = created.backing->materialize();
        QVERIFY(restored.succeeded()); QVERIFY(sameBytes(source, restored.image));
        created.backing.reset();
        QVERIFY(QFileInfo::exists(original)); // cleanup touches only its owned temporary file
    }
    void invalidRegionsAndBudgetsPreserveCaller() {
        QTemporaryDir directory;
        const auto source = pixels({600, 520}, QImage::Format_RGBA32FPx4);
        const QImage saved = source.copy();
        QCOMPARE(Backing::create({}, in(directory)).error, Error::InvalidInput);
        auto options = in(directory);
        options.maximumBytes = source.sizeInBytes(); // header/checksums also count
        QCOMPARE(Backing::create(source, options).error, Error::LimitExceeded);
        options = in(directory); options.maximumMetadataBytes = 32;
        QCOMPARE(Backing::create(source, options).error, Error::LimitExceeded);
        options = in(directory); options.maximumBytes = -1;
        QCOMPARE(Backing::create(source, options).error, Error::InvalidInput);
        options = in(directory); options.directory = directory.filePath(QStringLiteral("missing/directory"));
        QCOMPARE(Backing::create(source, options).error, Error::Io);
        QVERIFY(QDir(directory.path()).entryList(QDir::Files).isEmpty());
        const auto created = Backing::create(source, in(directory));
        QVERIFY(created.succeeded());
        // The endpoint constructor preserves INT_MAX without overflowing x + width.
        const QPoint farRight(std::numeric_limits<int>::max(), 0);
        for (const QRect region : {QRect(), QRect(-1, 0, 1, 1), QRect(0, 0, 513, 1),
                QRect(599, 0, 2, 1), QRect(0, 519, 1, 2), QRect(farRight, farRight)})
            QCOMPARE(created.backing->readRegion(region).error, Error::InvalidInput);
        QCOMPARE(created.backing->materialize(nullptr, source.sizeInBytes() - 1).error, Error::LimitExceeded);
        QCOMPARE(created.backing->readRegion({0, 0, 2, 2}, nullptr, 63).error, Error::LimitExceeded);
        QVERIFY(sameBytes(source, saved));
    }
    void corruptionMissingAndTruncation_data() {
        QTest::addColumn<int>("kind");
        QTest::newRow("missing") << 0;
        QTest::newRow("truncated") << 1;
        QTest::newRow("header") << 2;
        QTest::newRow("manifest") << 3;
        QTest::newRow("payload") << 4;
        QTest::newRow("extra-tail") << 5;
    }
    void corruptionMissingAndTruncation() {
        QFETCH(int, kind);
        QTemporaryDir directory;
        const auto created = Backing::create(pixels({200, 100}, QImage::Format_RGBA64), in(directory));
        QVERIFY(created.succeeded());
        const auto& backing = created.backing;
        if (kind == 0) QVERIFY(QFile::remove(backing->filePath()));
        else if (kind == 1 || kind == 5) {
            QFile file(backing->filePath());
            QVERIFY(file.open(QIODevice::ReadWrite));
            QVERIFY(file.resize(backing->storedBytes() + (kind == 1 ? -7 : 1)));
        } else corruptByte(backing->filePath(), kind == 2 ? 20 : kind == 3 ? 140
            : backing->storedBytes() - backing->descriptor().pixelBytes + 1);
        const auto result = backing->materialize();
        QVERIFY(!result.succeeded()); QVERIFY(result.image.isNull());
        QCOMPARE(result.error, kind == 0 ? Error::Io : Error::Corrupt);
        QCOMPARE(backing->readRegion({0, 0, 1, 1}).error, result.error);
    }
    void cancellationAndPartialFileCleanup() {
        QTemporaryDir directory;
        const auto source = pixels({4096, 2048}, QImage::Format_RGBA64); // 64MiB
        std::atomic_bool cancel{true};
        QCOMPARE(Backing::create(source, in(directory), &cancel).error, Error::Canceled);
        QVERIFY(QDir(directory.path()).entryList(QDir::Files).isEmpty());
        cancel = false;
        const auto options = in(directory);
        auto writing = std::async(std::launch::async, [&] { return Backing::create(source, options, &cancel); });
        bool observedTemporaryFile = false;
        QElapsedTimer deadline;
        deadline.start();
        while (deadline.elapsed() < 5000) {
            const auto files = QDir(directory.path()).entryInfoList(QDir::Files);
            // Windows may defer the directory entry's file-size update until
            // close. Existence proves create has opened its owned temp file;
            // cancellation now exercises cleanup after acquisition.
            if (!files.isEmpty()) {
                observedTemporaryFile = true; cancel = true; break;
            }
            if (writing.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const auto result = writing.get();
        QVERIFY(observedTemporaryFile);
        QCOMPARE(result.error, Error::Canceled);
        QVERIFY(!result.backing);
        QVERIFY(QDir(directory.path()).entryList(QDir::Files).isEmpty());
        cancel = false;
        const auto created = Backing::create(source, options);
        QVERIFY(created.succeeded());
        cancel = true;
        QCOMPARE(created.backing->materialize(&cancel).error, Error::Canceled);
        QCOMPARE(created.backing->readRegion({10, 10, 20, 20}, &cancel).error, Error::Canceled);
        QVERIFY(created.backing->descriptor().isValid());
        QVERIFY(QFileInfo::exists(created.backing->filePath()));
    }
};
#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(ExactImageBacking, ExactImageBackingTest)
#include "ExactImageBackingTest.moc"
