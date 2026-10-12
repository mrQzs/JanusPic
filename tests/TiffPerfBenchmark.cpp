// Manual native TIFF I/O baseline. Fixture preparation is a separate process;
// all encoded tile ranges are independent, unlike sparse addressability tests.
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"
#include "janus/core/IImagePyramid.h"
#include <tiffio.h>
#include <QColorSpace>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTemporaryDir>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <future>
#include <memory>
#include <thread>
#include <vector>

using namespace janus;
namespace {
constexpr int SourceSide = 4096;
constexpr int ChannelBits = 16;
constexpr int BytesPerPixel = 8;
constexpr char Generator[] = "janus-tiff-independent-rgba16-v1";
constexpr char Description[] =
    "4096x4096 unassociated RGBA16 sRGB. RGB is deterministic coordinate-hash high-entropy noise; "
    "alpha is 32768..65535. Reduced native IFDs are repeated 2x2 alpha-weighted box averages. "
    "Every padded tile is independently DEFLATE-encoded at level 6 and occupies a distinct nonoverlapping file range. "
    "This synthetic corpus measures I/O, decoding, and precision contracts; it is not a visual-quality corpus.";

struct Config final : base::IConfigStore {
    QVariant get(const QString&, const QVariant& fallback = {}) const override { return fallback; }
    void set(const QString&, const QVariant&) override {}
    void remove(const QString&) override {}
    void sync() override {}
};
struct Spec {
    int tile = 512;
    bool overview = false;
    QString name() const { return QStringLiteral("tile%1-%2").arg(tile).arg(overview ? "overview" : "no-overview"); }
    QString relativePath() const { return QStringLiteral("tiff/%1.tif").arg(name()); }
};
QList<Spec> specs(bool full) {
    QList<Spec> result;
    for (int tile : full ? QList<int>{256, 512, 1024} : QList<int>{512})
        for (bool overview : {false, true}) result.append({tile, overview});
    return result;
}
quint32 hash32(quint32 value) {
    value ^= value >> 16; value *= 0x7feb352dU;
    value ^= value >> 15; value *= 0x846ca68bU;
    return value ^ (value >> 16);
}
QRgba64 pixel(int x, int y) {
    const quint32 key = quint32(x) + quint32(y) * SourceSide;
    return qRgba64(quint16(hash32(key ^ 0x91e10da5U)), quint16(hash32(key ^ 0xb5297a4dU)),
        quint16(hash32(key ^ 0x68e31da4U)), quint16(32768U + (hash32(key ^ 0x1b56c4e9U) & 32767U)));
}
QList<QImage> corpusLevels() {
    QList<QImage> levels;
    QImage source(SourceSide, SourceSide, QImage::Format_RGBA64);
    if (source.isNull()) return {};
    source.setColorSpace(QColorSpace(QColorSpace::SRgb));
    for (int y = 0; y < SourceSide; ++y) {
        auto* row = reinterpret_cast<QRgba64*>(source.scanLine(y));
        for (int x = 0; x < SourceSide; ++x) row[x] = pixel(x, y);
    }
    levels.append(std::move(source));
    while (levels.last().width() > 256) {
        const auto& previous = levels.last();
        QImage next(previous.width() / 2, previous.height() / 2, QImage::Format_RGBA64);
        if (next.isNull()) return {};
        next.setColorSpace(previous.colorSpace());
        for (int y = 0; y < next.height(); ++y) {
            auto* out = reinterpret_cast<QRgba64*>(next.scanLine(y));
            const auto* row0 = reinterpret_cast<const QRgba64*>(previous.constScanLine(y * 2));
            const auto* row1 = reinterpret_cast<const QRgba64*>(previous.constScanLine(y * 2 + 1));
            for (int x = 0; x < next.width(); ++x) {
                quint64 a = 0, r = 0, g = 0, b = 0;
                for (QRgba64 value : {row0[x * 2], row0[x * 2 + 1], row1[x * 2], row1[x * 2 + 1]}) {
                    a += value.alpha();
                    r += quint64(value.red()) * value.alpha();
                    g += quint64(value.green()) * value.alpha();
                    b += quint64(value.blue()) * value.alpha();
                }
                out[x] = qRgba64(quint16((r + a / 2) / a), quint16((g + a / 2) / a),
                    quint16((b + a / 2) / a), quint16((a + 2) / 4));
            }
        }
        levels.append(std::move(next));
    }
    return levels;
}
using Tiff = std::unique_ptr<TIFF, decltype(&TIFFClose)>;
Tiff openTiff(const QString& path, const char* mode) {
#ifdef Q_OS_WIN
    return Tiff(TIFFOpenW(reinterpret_cast<const wchar_t*>(path.utf16()), mode), TIFFClose);
#else
    return Tiff(TIFFOpen(path.toUtf8().constData(), mode), TIFFClose);
#endif
}
bool writeDirectory(TIFF* file, const QImage& image, int tile, bool reduced) {
    const quint16 alpha = EXTRASAMPLE_UNASSALPHA;
    const QByteArray icc = image.colorSpace().iccProfile();
    if (!TIFFSetField(file, TIFFTAG_IMAGEWIDTH, uint32_t(image.width()))
        || !TIFFSetField(file, TIFFTAG_IMAGELENGTH, uint32_t(image.height()))
        || !TIFFSetField(file, TIFFTAG_BITSPERSAMPLE, ChannelBits)
        || !TIFFSetField(file, TIFFTAG_SAMPLESPERPIXEL, 4)
        || !TIFFSetField(file, TIFFTAG_SAMPLEFORMAT, SAMPLEFORMAT_UINT)
        || !TIFFSetField(file, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG)
        || !TIFFSetField(file, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB)
        || !TIFFSetField(file, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT)
        || !TIFFSetField(file, TIFFTAG_EXTRASAMPLES, 1, &alpha)
        || !TIFFSetField(file, TIFFTAG_SUBFILETYPE, uint32_t(reduced ? FILETYPE_REDUCEDIMAGE : 0))
        || !TIFFSetField(file, TIFFTAG_TILEWIDTH, uint32_t(tile))
        || !TIFFSetField(file, TIFFTAG_TILELENGTH, uint32_t(tile))
        || !TIFFSetField(file, TIFFTAG_COMPRESSION, COMPRESSION_ADOBE_DEFLATE)
        || !TIFFSetField(file, TIFFTAG_ZIPQUALITY, 6)
        || !TIFFSetField(file, TIFFTAG_SOFTWARE, Generator)
        || !TIFFSetField(file, TIFFTAG_IMAGEDESCRIPTION, Description)
        || !TIFFSetField(file, TIFFTAG_ICCPROFILE, uint32_t(icc.size()), icc.constData())) return false;
    std::vector<quint16> block(size_t(tile) * tile * 4);
    const tmsize_t tileBytes = tmsize_t(block.size() * sizeof(quint16));
    for (int ty = 0; ty < image.height(); ty += tile) for (int tx = 0; tx < image.width(); tx += tile) {
        std::fill(block.begin(), block.end(), quint16(0));
        for (int y = 0; y < tile && ty + y < image.height(); ++y) {
            const auto* row = reinterpret_cast<const QRgba64*>(image.constScanLine(ty + y));
            for (int x = 0; x < tile && tx + x < image.width(); ++x) {
                const auto value = row[tx + x];
                auto* channels = block.data() + (size_t(y) * tile + x) * 4;
                channels[0] = value.red(); channels[1] = value.green();
                channels[2] = value.blue(); channels[3] = value.alpha();
            }
        }
        const auto index = TIFFComputeTile(file, uint32_t(tx), uint32_t(ty), 0, 0);
        if (TIFFWriteEncodedTile(file, index, block.data(), tileBytes) != tileBytes) return false;
    }
    return TIFFWriteDirectory(file) == 1;
}
bool auditStorage(const QString& path, const Spec& spec, QJsonArray& directories, QString& error) {
    auto file = openTiff(path, "r");
    if (!file) { error = "cannot reopen generated TIFF"; return false; }
    struct Range { quint64 offset, bytes; };
    std::vector<Range> ranges;
    const quint64 physical = quint64(QFileInfo(path).size());
    int level = 0;
    do {
        uint32_t width = 0, height = 0, tileWidth = 0, tileHeight = 0;
        uint64_t* offsets = nullptr; uint64_t* counts = nullptr;
        if (!TIFFIsTiled(file.get()) || !TIFFGetField(file.get(), TIFFTAG_IMAGEWIDTH, &width)
            || !TIFFGetField(file.get(), TIFFTAG_IMAGELENGTH, &height)
            || !TIFFGetField(file.get(), TIFFTAG_TILEWIDTH, &tileWidth)
            || !TIFFGetField(file.get(), TIFFTAG_TILELENGTH, &tileHeight)
            || !TIFFGetField(file.get(), TIFFTAG_TILEOFFSETS, &offsets)
            || !TIFFGetField(file.get(), TIFFTAG_TILEBYTECOUNTS, &counts)
            || width != uint32_t(SourceSide >> level) || height != width
            || tileWidth != uint32_t(spec.tile) || tileHeight != tileWidth) {
            error = "generated TIFF directory contract mismatch"; return false;
        }
        quint64 encodedBytes = 0;
        const auto count = TIFFNumberOfTiles(file.get());
        for (uint32_t tile = 0; tile < count; ++tile) {
            if (!offsets[tile] || !counts[tile] || offsets[tile] > physical || counts[tile] > physical - offsets[tile]) {
                error = "generated TIFF tile range is invalid"; return false;
            }
            ranges.push_back({offsets[tile], counts[tile]}); encodedBytes += counts[tile];
        }
        directories.append(QJsonObject{{"width", qint64(width)}, {"height", qint64(height)},
            {"tileCount", qint64(count)}, {"encodedBytes", qint64(encodedBytes)},
            {"logicalBytes", qint64(width) * height * BytesPerPixel}});
        ++level;
    } while (TIFFReadDirectory(file.get()));
    if (level != (spec.overview ? 5 : 1)) { error = "generated TIFF level count mismatch"; return false; }
    std::sort(ranges.begin(), ranges.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });
    for (size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i - 1].offset + ranges[i - 1].bytes > ranges[i].offset) {
            error = "generated TIFF tiles alias or overlap"; return false;
        }
    return true;
}
QString fileHash(const QString& path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) ? QString::fromLatin1(hash.result().toHex()) : QString{};
}
bool writeJson(const QString& path, const QJsonObject& data) {
    QSaveFile file(path); const auto bytes = QJsonDocument(data).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
QJsonObject readJson(const QString& path) {
    QFile file(path); if (!file.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
bool prepare(const QString& root, bool full, QString& error) {
    if (!TIFFIsCODECConfigured(COMPRESSION_ADOBE_DEFLATE)) { error = "libtiff DEFLATE codec is unavailable"; return false; }
    QDir dir(root);
    if (!dir.mkpath("tiff")) { error = "cannot create TIFF fixture directory"; return false; }
    const QString manifestPath = dir.filePath("tiff-fixture-manifest.json");
    QJsonObject manifest = readJson(manifestPath);
    if (!manifest.isEmpty() && (manifest.value("schema").toInt() != 1 || manifest.value("generator").toString() != Generator)) {
        error = "existing TIFF manifest is incompatible; use a fresh directory"; return false;
    }
    QJsonArray entries = manifest.value("entries").toArray();
    QList<QImage> levels;
    for (const auto spec : specs(full)) {
        const QString path = dir.filePath(spec.relativePath());
        if (QFile::exists(path)) {
            QJsonObject existing;
            for (const auto& entry : entries) if (entry.toObject().value("scene").toString() == spec.name()) existing = entry.toObject();
            if (existing.isEmpty() || existing.value("sha256").toString() != fileHash(path)) {
                error = "existing TIFF fixture is untracked or changed; use a fresh directory"; return false;
            }
            continue;
        }
        if (levels.isEmpty()) levels = corpusLevels();
        if (levels.size() != 5) { error = "cannot allocate TIFF fixture pixels"; return false; }
        // QTemporaryFile::close() retains its native handle. On Windows that
        // handle can prevent the external TIFF writer from opening the file,
        // and it lacks FILE_SHARE_DELETE for a separate QFile::rename(). A
        // same-volume temporary directory owns cleanup without owning a file
        // handle; libtiff alone creates and closes the staged TIFF.
        QTemporaryDir temporary(dir.filePath("tiff/.preparing-XXXXXX"));
        if (!temporary.isValid()) { error = "cannot create temporary TIFF directory"; return false; }
        const QString staged = temporary.filePath("image.tif");
        {
            auto file = openTiff(staged, "wl");
            if (!file) { error = "cannot open TIFF writer"; return false; }
            for (int level = 0; level < (spec.overview ? levels.size() : 1); ++level)
                if (!writeDirectory(file.get(), levels[level], spec.tile, level != 0)) {
                    error = "TIFF tile encoding failed"; return false;
                }
        }
        QJsonArray nativeLevels;
        if (!auditStorage(staged, spec, nativeLevels, error)) return false;
        const QString hash = fileHash(staged);
        if (hash.isEmpty()) { error = "cannot hash generated TIFF fixture"; return false; }
        QFile stagedFile(staged);
        if (!stagedFile.rename(path)) {
            error = QStringLiteral("cannot publish generated TIFF fixture: %1").arg(stagedFile.errorString());
            return false;
        }
        for (qsizetype i = entries.size(); i > 0; --i)
            if (entries[i - 1].toObject().value("scene").toString() == spec.name()) entries.removeAt(i - 1);
        qint64 logicalPyramid = 0;
        for (const auto& native : nativeLevels) logicalPyramid += native.toObject().value("logicalBytes").toInteger();
        entries.append(QJsonObject{{"scene", spec.name()}, {"path", spec.relativePath()},
            {"size", QFileInfo(path).size()}, {"physicalBytes", QFileInfo(path).size()}, {"sha256", hash},
            {"width", SourceSide}, {"height", SourceSide}, {"channelBits", ChannelBits}, {"channels", 4},
            {"tileSide", spec.tile}, {"nativeOverview", spec.overview}, {"independentTileRanges", true},
            {"logicalBytes", qint64(SourceSide) * SourceSide * BytesPerPixel}, {"logicalPyramidBytes", logicalPyramid},
            {"nativeLevels", nativeLevels}, {"compression", "DEFLATE level 6"}});
        // Publish after each complete file so an interrupted matrix can resume.
        if (!writeJson(manifestPath, {{"schema", 1}, {"generator", Generator}, {"description", Description}, {"entries", entries}})) {
            error = "cannot publish TIFF manifest"; return false;
        }
    }
    return true;
}

double elapsedMs(const QElapsedTimer& timer) { return double(timer.nsecsElapsed()) / 1e6; }
QJsonArray dimensions(const QList<QSize>& sizes) {
    QJsonArray result; for (const QSize size : sizes) result.append(QJsonArray{size.width(), size.height()}); return result;
}
class Run {
public:
    void metric(const char* name, double value, const char* unit = "ms") {
        measurements.append(QJsonObject{{"name", name}, {"value", value}, {"unit", unit}});
    }
    bool failure(const QString& value) { ++failures; if (error.isEmpty()) error = value; return false; }
    bool valid(const QImage& image, QSize size, bool fullPrecision = true) {
        if (image.size() != size || (fullPrecision && image.format() != QImage::Format_RGBA64)
            || image.colorSpace() != QColorSpace(QColorSpace::SRgb)) return failure("ROI size, precision, or ICC contract failed");
        returnedBytes += image.sizeInBytes(); return true;
    }
    void distribution(const char* name, QList<double> samples) {
        std::sort(samples.begin(), samples.end());
        const qsizetype last = samples.size() - 1;
        if (last < 0) return;
        const double p95 = samples[qBound<qsizetype>(0, qsizetype(std::ceil(samples.size() * 0.95)) - 1, last)];
        distributions.insert(QLatin1String(name), QJsonObject{{"count", samples.size()}, {"minMs", samples.first()},
            {"medianMs", samples[(samples.size() - 1) / 2]},
            {"p95Ms", samples.size() >= 50 ? QJsonValue(p95) : QJsonValue(QJsonValue::Null)},
            {"maxMs", samples.last()}});
        measurements.append(QJsonObject{{"name", QString::fromLatin1(name) + "_median"}, {"value", samples[(samples.size() - 1) / 2]}, {"unit", "ms"}});
        if (samples.size() >= 50)
            measurements.append(QJsonObject{{"name", QString::fromLatin1(name) + "_p95"}, {"value", p95}, {"unit", "ms"}});
    }
    bool execute(const QString& path) {
        Config config;
        QElapsedTimer init; init.start();
        std::unique_ptr<core::CoreContext> context;
        std::shared_ptr<const core::IImagePyramid> pyramid;
        {
            base::PerfScope scope("tiff.benchmark.init");
            context = std::make_unique<core::CoreContext>(&base::Logger::instance(), &config);
            context->registerBuiltinImageSources();
            auto stream = context->imageSources()->open(path);
            auto* tiled = stream ? dynamic_cast<core::ITiledImageStream*>(stream.get()) : nullptr;
            pyramid = tiled ? tiled->pyramid(0) : nullptr;
            if (!pyramid) { scope.outcome("failed"); return failure("registry did not provide a native TIFF pyramid"); }
        }
        metric("init_registry_open_index", elapsedMs(init));
        levels = pyramid->levelSizes();
        if (levels.isEmpty() || levels.first() != QSize(SourceSide, SourceSide)) return failure("native provider full size mismatch");
        // Stream is already gone: the benchmark also uses the provider's
        // independent lifetime contract, not a private TiffImageSource API.
        QList<double> forward, backward;
        const auto operation = base::perfNewContext();
        QElapsedTimer process; process.start();
        {
            base::PerfScope phase("tiff.benchmark.roi_pan", operation);
            for (int sample = 0; sample < 64; ++sample) {
                const int index = sample < 32 ? sample : 63 - sample;
                const int side = 258; // Renderer-sized ROI with its halo; crosses native block boundaries.
                const int x = (index % 8) * (SourceSide - side) / 7;
                const int y = (index / 8) * (SourceSide - side) / 3;
                const QRect region(x, y, side, side);
                const auto request = base::perfNewContext(operation);
                base::PerfScope read("tiff.benchmark.roi", request, qint64(side) * side * BytesPerPixel);
                base::perfCounter("tiff.benchmark.level", 0, request);
                QElapsedTimer timer; timer.start();
                const QImage image = pyramid->readRegion(0, region);
                const double ms = elapsedMs(timer);
                if (!valid(image, region.size())) { read.outcome("failed"); phase.outcome("failed"); return false; }
                for (QPoint local : {QPoint(0, 0), QPoint(side / 2, side / 2), QPoint(side - 1, side - 1)})
                    if (image.pixelColor(local).rgba64() != pixel(x + local.x(), y + local.y())) {
                        read.outcome("failed"); phase.outcome("failed"); return failure("level-zero ROI does not match deterministic source pixels");
                    }
                (sample < 32 ? forward : backward).append(ms);
                rawSamples.append(QJsonObject{{"phase", sample < 32 ? "forward" : "return"}, {"index", sample},
                    {"level", 0}, {"region", QJsonArray{x, y, side, side}}, {"durationMs", ms}, {"bytes", image.sizeInBytes()}});
            }
        }
        metric("roi_pan_total", elapsedMs(process));
        distribution("roi_forward", forward); distribution("roi_return", backward);
        QList<double> all = forward; all.append(backward); distribution("roi_all", all);
        {
            base::PerfScope scope("tiff.benchmark.preview");
            QElapsedTimer timer; timer.start();
            const auto preview = core::pyramidPreview(pyramid);
            metric("preview", elapsedMs(timer));
            if (preview.isNull() || preview.width() > 2048 || preview.height() > 2048
                || preview.sizeInBytes() > 16LL * 1024 * 1024 || !valid(preview, preview.size())) {
                scope.outcome("failed"); return failure("bounded TIFF preview failed");
            }
            previewSize = preview.size(); previewBytes = preview.sizeInBytes();
        }
        // Native and synthetic levels are reported separately by actual size;
        // this is not a visual-quality comparison of different resamplers.
        for (int requested : {1, 2, 4}) {
            if (requested >= levels.size()) continue;
            const QSize size = levels[requested];
            const QSize patch(std::min(128, size.width()), std::min(128, size.height()));
            const QRect region(QPoint((size.width() - patch.width()) / 2, (size.height() - patch.height()) / 2), patch);
            base::PerfScope scope("tiff.benchmark.lower_level");
            base::perfCounter("tiff.benchmark.level", requested);
            QElapsedTimer timer; timer.start();
            const auto image = pyramid->readRegion(requested, region);
            const double ms = elapsedMs(timer);
            if (!valid(image, patch)) { scope.outcome("failed"); return false; }
            rawSamples.append(QJsonObject{{"phase", "lower_level"}, {"level", requested},
                {"levelSize", QJsonArray{size.width(), size.height()}}, {"durationMs", ms}, {"bytes", image.sizeInBytes()}});
        }
        {
            base::PerfScope scope("tiff.benchmark.pre_cancelled");
            std::atomic_bool cancel{true};
            QElapsedTimer timer; timer.start();
            const auto result = pyramid->readRegion(0, QRect(0, 0, 258, 258), &cancel);
            metric("pre_cancelled_latency", elapsedMs(timer));
            if (!result.isNull()) { scope.outcome("failed"); return failure("pre-cancelled TIFF request returned pixels"); }
            ++cancelled;
            scope.outcome("cancelled");
        }
        {
            const auto request = base::perfNewContext();
            base::PerfScope scope("tiff.benchmark.racing_cancel", request);
            struct Pending {
                std::atomic_bool cancel{false}, entered{false};
                std::promise<QImage> result;
            };
            const auto pending = std::make_shared<Pending>();
            auto future = pending->result.get_future();
            std::thread worker([pyramid, pending, request, level = int(levels.size()) - 1] {
                try {
                    base::PerfScope read("tiff.benchmark.cancel_worker", request);
                    pending->entered.store(true, std::memory_order_release);
                    auto image = pyramid->readRegion(level, QRect(0, 0, 1, 1), &pending->cancel);
                    if (image.isNull()) read.outcome("cancelled");
                    pending->result.set_value(std::move(image));
                } catch (...) { pending->result.set_exception(std::current_exception()); }
            });
            QElapsedTimer launch; launch.start();
            while (!pending->entered.load(std::memory_order_acquire) && launch.elapsed() < 30000) std::this_thread::yield();
            const bool alreadyDone = future.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready;
            QElapsedTimer timer; timer.start(); pending->cancel.store(true, std::memory_order_release);
            const auto status = future.wait_for(std::chrono::seconds(30));
            if (status != std::future_status::ready) {
                // A broken cancellation path must not hang the benchmark's
                // error report in std::async's joining future destructor. All
                // detached captures own their storage/provider until exit.
                worker.detach(); scope.outcome("failed");
                return failure("TIFF cancellation exceeded 30 seconds");
            }
            worker.join();
            const auto result = future.get();
            metric("racing_cancel_drain", elapsedMs(timer));
            if (result.isNull()) { ++cancelled; scope.outcome("cancelled"); }
            else { ++completedAtCancel; scope.outcome("completed_before_cancel_observed"); }
            cancellation = {{"requestAlreadyCompleted", alreadyDone}, {"returnedNull", result.isNull()},
                {"kind", "Cancellation races one provider read; a fast completed read is recorded, not falsely counted as interrupted."}};
        }
        // Verify a cancelled operation did not poison subsequent native reads.
        const auto retried = pyramid->readRegion(0, QRect(113, 227, 32, 32));
        return valid(retried, QSize(32, 32));
    }
    QJsonObject result() const {
        return {{"success", error.isEmpty() && failures == 0}, {"error", error}, {"failedRequests", failures},
            {"cancelledRequests", cancelled}, {"completedAtCancel", completedAtCancel}, {"cancellation", cancellation},
            {"levels", dimensions(levels)}, {"previewSize", QJsonArray{previewSize.width(), previewSize.height()}},
            {"previewBytes", previewBytes}, {"returnedBytes", returnedBytes}, {"measurements", measurements},
            {"distributions", distributions}, {"rawSamples", rawSamples}};
    }
    QString error;
    int failures = 0, cancelled = 0, completedAtCancel = 0;
    qint64 returnedBytes = 0, previewBytes = 0;
    QSize previewSize;
    QList<QSize> levels;
    QJsonArray measurements, rawSamples;
    QJsonObject distributions, cancellation;
};
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"prepare-fixtures", "Prepare independent encoded TIFF fixtures only", "directory"});
    parser.addOption({"full-matrix", "Prepare tile256/512/1024 with and without native overviews (default: tile512 pair)"});
    parser.addOption({"fixtures", "Prepared fixture root", "directory"});
    parser.addOption({"scene", "tile256|512|1024-overview|no-overview", "name", "tile512-overview"});
    parser.addOption({"output", "Result and trace directory", "directory", "tiff-perf-results"});
    parser.addOption({"verify-fixture", "Verify complete fixture SHA-256 before measurement (warms OS file cache)"});
    parser.process(app);
    if (parser.isSet("prepare-fixtures")) {
        QString error;
        if (!prepare(parser.value("prepare-fixtures"), parser.isSet("full-matrix"), error)) {
            // Qt's Windows message handler can send qCritical only to the
            // debugger. Fixture preparation must diagnose a failed CI pipe.
            const auto message = error.toUtf8();
            std::fprintf(stderr, "TIFF fixture preparation failed: %s\n", message.constData());
            return 2;
        }
        return 0;
    }
    const QString output = QDir(parser.value("output")).absolutePath();
    if (!QDir().mkpath(output)) return 2;
    const QString scene = parser.value("scene");
    const QDir root(parser.value("fixtures"));
    const auto manifest = readJson(root.filePath("tiff-fixture-manifest.json"));
    QJsonObject entry;
    for (const auto& item : manifest.value("entries").toArray())
        if (item.toObject().value("scene").toString() == scene) entry = item.toObject();
    QString path, error;
    Spec selected;
    bool known = false;
    for (const auto spec : specs(true)) if (spec.name() == scene) { selected = spec; known = true; }
    if (parser.value("fixtures").isEmpty() || !known || manifest.value("schema").toInt() != 1
        || manifest.value("generator").toString() != Generator || entry.isEmpty()
        || entry.value("path").toString() != selected.relativePath() || !entry.value("independentTileRanges").toBool())
        error = "TIFF scene or prepared manifest is missing or incompatible";
    else {
        path = root.filePath(selected.relativePath());
        if (!QFileInfo(path).isFile() || QFileInfo(path).size() != entry.value("size").toInteger())
            error = "TIFF fixture is missing or has changed size";
        else if (parser.isSet("verify-fixture") && fileHash(path) != entry.value("sha256").toString())
            error = "TIFF fixture SHA-256 mismatch";
    }
    const bool traceDisabled = qEnvironmentVariable("JANUS_PERF_DISABLE") == "1";
    std::unique_ptr<base::PerfSession> session;
    if (error.isEmpty() && !traceDisabled) {
        base::PerfOptions options; options.outputDirectory = QDir(output).filePath("trace"); options.role = "tiff-benchmark"; options.sampleIntervalMs = 10;
        options.compressedTimeline = qEnvironmentVariable("JANUS_PERF_COMPRESS_TIMELINE") == "1";
        session = std::make_unique<base::PerfSession>(options);
        if (!session->started()) error = "performance trace could not start";
    }
    QJsonObject result;
    if (error.isEmpty()) {
        base::capGlobalThreadPool();
        Run run;
        {
            base::PerfScope scope("tiff.benchmark.scene", base::perfNewContext());
            try { if (!run.execute(path)) scope.outcome("failed"); }
            catch (...) { run.failure("native TIFF benchmark threw an exception"); scope.outcome("failed"); }
        }
        result = run.result();
    } else result = {{"success", false}, {"error", error}, {"measurements", QJsonArray{}}};
    const auto report = session ? session->stop() : base::PerfReport{};
    result.insert("schema", 1); result.insert("scene", scene); result.insert("fixture", entry);
    result.insert("description", Description); result.insert("qtVersion", qVersion());
    result.insert("tiffVersion", QString::fromLatin1(TIFFGetVersion()));
    result.insert("cachePrecondition", parser.isSet("verify-fixture")
        ? "Whole-file SHA-256 was verified before tracing and may warm the OS file cache. No OS cache eviction is performed."
        : "Manifest and file size checked; OS file cache is uncontrolled. No whole-file read or OS cache eviction in this process before initialization.");
    result.insert("sha256VerifiedInProcess", parser.isSet("verify-fixture") && error.isEmpty());
    result.insert("traceEnabled", !traceDisabled); result.insert("traceComplete", report.complete);
    result.insert("traceError", report.error); result.insert("droppedEvents", qint64(report.droppedEvents));
    result.insert("trace", report.tracePath); result.insert("rawTrace", report.rawPath); result.insert("summary", report.summaryPath);
    const bool okay = result.value("success").toBool() && (traceDisabled
        || (report.complete && report.error.isEmpty() && !report.overflow && !report.droppedEvents));
    result.insert("success", okay);
    const QString resultPath = QDir(output).filePath("tiff-result.json");
    if (!writeJson(resultPath, result)) return 2;
    qInfo().noquote() << resultPath;
    return okay ? 0 : 1;
}
