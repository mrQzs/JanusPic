// Process-isolated benchmark; see scripts/run-perf.py. No default CTest timing gate.
#include "BenchUtil.h"
#include "PerfBenchmarkWait.h"
#include "DocumentSession.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"
#include "../libs/ai/src/PerfImageIo.h"

#include "ColorAdjustEngine.h"
#include "ConvertEngine.h"
#include "Lut3D.h"
#include "MosaicEngine.h"

#include "janus/imgkernel/Clahe.h"
#include "janus/imgkernel/Resample.h"
#include "janus/imgkernel/Retinex.h"
#include "janus/imgkernel/Warp.h"

#include "ZipCentralDirectory.h"
#include "janus/core/CoreContext.h"
#include "janus/core/DisplayColor.h"
#include "janus/core/DisplayColorLut3D.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/IImagePyramid.h"
#include "janus/core/JxlLosslessCodec.h"
#include "janus/core/Precision.h"
#include "janus/core/QuickSaver.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/plugin/EventBus.h"

#include <QtMath>
#include <QtTest>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QImageWriter>
#include <QTemporaryDir>
#include <QTextStream>

#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QSet>
#include <QSysInfo>
#include <QThread>
#include <stdexcept>
#include <typeinfo>
#include <array>
#include <cmath>

using namespace janus;

namespace {

constexpr int kW = 4096, kH = 3072;   // 12.6MP:主流单反/手机档

QImage makeGradient(QImage::Format fmt) {
    QImage img(kW, kH, fmt);
    const bool deep = core::isDeepColor(img);
    for (int y = 0; y < kH; ++y) {
        if (deep) {
            auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
            for (int x = 0; x < kW; ++x) {
                const quint16 r = quint16((x * 16 + y) & 0xFFFF);
                row[x] = qRgba64(r, quint16(65535 - r), quint16((x + y * 7) & 0xFFFF), 65535);
            }
        } else {
            auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < kW; ++x)
                row[x] = qRgba((x / 16) & 0xFF, 255 - ((y / 12) & 0xFF), (x + y) & 0xFF, 255);
        }
    }
    return img;
}

// 片P2:确定性伪随机噪声 fixture(xorshift32,种子写死)——跨运行/跨机器
// 同 fixture,数值可历史对照(禁用时间/random_device 种子:不可复现即不可
// 对照)。渐变 fixture 对 PNG/JPEG 高度可压缩,压缩/解码/导出场景的绝对值
// 与排序被显著扭曲(07-06 基线 Codex 复核结论)——噪声版是这类场景的真实
// 负载上界对照。单一状态流贯穿全图(勿逐行重置种子:行间重复会被 PNG
// 行间预测器压掉,破坏「不可压缩」语义)。
QImage makeNoise(QImage::Format fmt) {
    QImage img(kW, kH, fmt);
    const bool deep = core::isDeepColor(img);
    quint32 s = 0x9E3779B9u;   // 固定种子;哨兵断言锁定其不漂移
    const auto next = [&s] {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    };
    for (int y = 0; y < kH; ++y) {
        if (deep) {
            auto* row = reinterpret_cast<QRgba64*>(img.scanLine(y));
            for (int x = 0; x < kW; ++x) {
                const quint32 a = next();
                const quint32 b = next();
                row[x] = qRgba64(quint16(a & 0xFFFF), quint16(a >> 16),
                                 quint16(b & 0xFFFF), 65535);
            }
        } else {
            auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < kW; ++x) {
                const quint32 v = next();
                row[x] = qRgba(int(v & 0xFF), int((v >> 8) & 0xFF),
                               int((v >> 16) & 0xFF), 255);
            }
        }
    }
    return img;
}

color_adjust::Params fullColorParams() {
    color_adjust::Params p;
    p.brightness = 15; p.contrast = 1.25; p.gamma = 1.1;
    p.temperature = 20; p.tint = -10;
    p.shadows = 20; p.highlights = -15; p.whites = 10; p.blacks = -10;
    p.saturation = 1.3; p.vibrance = 25;
    p.curveRgb = {QPointF(0, 0), QPointF(0.4, 0.35), QPointF(0.7, 0.8), QPointF(1, 1)};
    // 触发 HSL 逐像素分支——注意仅设 2 域,非 8 域全开的最坏路径
    //(Codex 复核:评估 HSL 最坏成本时勿用本数据外推)。
    p.hsl[0].hue = 20; p.hsl[3].saturation = -30;
    return p;
}

// 片P4:HSL 八域全开最坏参数——fullColorParams 仅开 2 域(07-06 基线
// Codex 钉过:评估 HSL 最坏成本勿用其外推)。八域 hue/sat/light 全部非零,
// 逐像素权重 exp 走满 8 次(apply/applyDeep 同构),即 HSL 的最坏路径。
color_adjust::Params hsl8WorstParams() {
    color_adjust::Params p = fullColorParams();   // 保持其他参数同 full,只放大 HSL 维度
    for (size_t i = 0; i < p.hsl.size(); ++i) {
        p.hsl[i].hue = (i % 2) ? -40 : 40;
        p.hsl[i].saturation = (i % 2) ? 30 : -30;
        p.hsl[i].lightness = (i % 2) ? -20 : 20;
    }
    return p;
}

convert_engine::DevelopParams fullDevelopParams() {
    convert_engine::DevelopParams p;
    p.exposure = 25; p.contrast = 20; p.temperature = 6200; p.tint = 8;
    p.highlights = -30; p.shadows = 25; p.saturation = 15; p.vibrance = 20;
    p.dehaze = 10; p.lumaNR = 30; p.chromaNR = 25;
    return p;
}

quint32 benchCrc32(const QByteArray& data) noexcept {
    quint32 crc = 0xFFFFFFFFu;
    const auto* p = reinterpret_cast<const unsigned char*>(data.constData());
    for (qsizetype i = 0, n = data.size(); i < n; ++i) {
        crc ^= p[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

void appendLe16(QByteArray& out, quint16 v) {
    const char buf[2] = {char(v & 0xFFu), char((v >> 8) & 0xFFu)};
    out.append(buf, 2);
}

void appendLe32(QByteArray& out, quint32 v) {
    const char buf[4] = {
        char(v & 0xFFu), char((v >> 8) & 0xFFu),
        char((v >> 16) & 0xFFu), char((v >> 24) & 0xFFu)};
    out.append(buf, 4);
}

void buildDeflateCbzArchive(const QString& cbzPath, const QByteArray& pageJpgBytes, int pageCount) {
    const QByteArray zlibWrapped = qCompress(pageJpgBytes, 1);
    if (zlibWrapped.size() <= 10)
        throw std::runtime_error("qCompress failed while building CBZ benchmark fixture");
    const QByteArray rawDeflate = zlibWrapped.mid(6, zlibWrapped.size() - 10);
    const quint32 crc = benchCrc32(pageJpgBytes);
    const auto compSize = quint32(rawDeflate.size());
    const auto uncompSize = quint32(pageJpgBytes.size());

    QSaveFile out(cbzPath);
    if (!out.open(QIODevice::WriteOnly))
        throw std::runtime_error("Cannot open temporary CBZ benchmark file");

    QByteArray cd;
    quint32 offset = 0;
    for (int i = 0; i < pageCount; ++i) {
        // Non-zero-padded names ("page_1.jpg" .. "page_300.jpg") exercise natural sort.
        const QByteArray name = QStringLiteral("vol01/page_%1.jpg").arg(i + 1).toUtf8();
        QByteArray lfh;
        lfh.reserve(30 + name.size());
        appendLe32(lfh, 0x04034B50u);
        appendLe16(lfh, 20);
        appendLe16(lfh, 0x0800u); // UTF-8
        appendLe16(lfh, 8);       // Deflate
        appendLe16(lfh, 0);
        appendLe16(lfh, 0);
        appendLe32(lfh, crc);
        appendLe32(lfh, compSize);
        appendLe32(lfh, uncompSize);
        appendLe16(lfh, quint16(name.size()));
        appendLe16(lfh, 0);
        lfh.append(name);

        if (out.write(lfh) != lfh.size() || out.write(rawDeflate) != rawDeflate.size())
            throw std::runtime_error("Failed writing CBZ local entry");

        appendLe32(cd, 0x02014B50u);
        appendLe16(cd, 20);
        appendLe16(cd, 20);
        appendLe16(cd, 0x0800u);
        appendLe16(cd, 8);
        appendLe16(cd, 0);
        appendLe16(cd, 0);
        appendLe32(cd, crc);
        appendLe32(cd, compSize);
        appendLe32(cd, uncompSize);
        appendLe16(cd, quint16(name.size()));
        appendLe16(cd, 0);
        appendLe16(cd, 0);
        appendLe16(cd, 0);
        appendLe16(cd, 0);
        appendLe32(cd, 0);
        appendLe32(cd, offset);
        cd.append(name);

        offset += quint32(lfh.size()) + compSize;
    }

    QByteArray eocd;
    appendLe32(eocd, 0x06054B50u);
    appendLe16(eocd, 0);
    appendLe16(eocd, 0);
    appendLe16(eocd, quint16(pageCount));
    appendLe16(eocd, quint16(pageCount));
    appendLe32(eocd, quint32(cd.size()));
    appendLe32(eocd, offset);
    appendLe16(eocd, 0);

    if (out.write(cd) != cd.size() || out.write(eocd) != eocd.size() || !out.commit())
        throw std::runtime_error("Failed committing CBZ benchmark file");
}

}  // namespace

namespace {
void require(bool ok, const QString& message) {
    if (!ok) throw std::runtime_error(message.toUtf8().constData());
}
void writeJson(const QString& path, const QJsonObject& value) {
    QSaveFile file(path);
    require(file.open(QIODevice::WriteOnly), QStringLiteral("Cannot write: ") + path);
    const QByteArray bytes = QJsonDocument(value).toJson(QJsonDocument::Indented);
    require(file.write(bytes) == bytes.size() && file.commit(), QStringLiteral("Incomplete write: ") + path);
}
QByteArray fileHash(const QString& path) {
    QFile file(path);
    require(file.open(QIODevice::ReadOnly), QStringLiteral("Cannot hash fixture: ") + path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    require(hash.addData(&file), QStringLiteral("Cannot read fixture: ") + path);
    return hash.result().toHex();
}
QJsonObject memoryJson(const bench::MemSample& memory) {
    QJsonObject result{{"supported", memory.supported}};
    if (memory.supported) {
        result["workingSetMiB"] = memory.workingSetMB;
        result["privateMiB"] = memory.privateMB;
        result["processLifetimePeakWorkingSetMiB"] = memory.peakMB;
    }
    return result;
}

// A preparation-only process writes encoded inputs. Measurement processes never
// generate, encode or copy fixtures. The runner verifies all hashes beforehand.
void prepareFixtures(const QString& root, const QString& photoSource) {
    QDir dir(root);
    require(!dir.exists() || dir.entryList(QDir::NoDotAndDotDot | QDir::AllEntries).isEmpty(),
            QStringLiteral("Fixture directory must be new or empty: ") + root);
    require(dir.mkpath(QStringLiteral("nav")) && dir.mkpath(QStringLiteral("burst")),
            QStringLiteral("Cannot create fixture directory"));
    QJsonArray entries;
    const auto add = [&](const QString& name, QSize size, int bits, const char* pattern) {
        const QString path = dir.filePath(name);
        entries.append(QJsonObject{{"path", name}, {"size", double(QFileInfo(path).size())},
            {"sha256", QString::fromLatin1(fileHash(path))}, {"width", size.width()},
            {"height", size.height()}, {"channelBits", bits}, {"pattern", QString::fromLatin1(pattern)}});
    };
    QImageReader photoReader(photoSource);
    const QSize photoSize = photoReader.size();
    require(!photoSource.isEmpty() && photoReader.format() == "jpeg" && !photoSize.isEmpty(),
            "Preparation requires a readable JPEG --photo-source photograph");
    require(QFile::copy(photoSource, dir.filePath("photo.jpg")), "Cannot copy photograph fixture");
    add("photo.jpg", photoSize, 8, "user-photograph-encoded-original");
    for (const bool noise : {false, true}) {
        for (const bool deep : {false, true}) {
            const auto format = deep ? QImage::Format_RGBX64 : QImage::Format_ARGB32;
            const QImage image = noise ? makeNoise(format) : makeGradient(format);
            require(!image.isNull(), QStringLiteral("Fixture allocation failed"));
            const QString stem = QString(noise ? "n" : "g") + (deep ? "16" : "8");
            const QStringList formats = deep ? QStringList{"png", "tif"} : QStringList{"png", "jpg"};
            for (const QString& suffix : formats) {
                const QString name = stem + '.' + suffix;
                QImageWriter writer(dir.filePath(name), suffix == "tif" ? QByteArray("tiff") : suffix.toLatin1());
                if (suffix == "jpg") writer.setQuality(92);
                require(writer.write(image), QStringLiteral("Fixture encode failed: ") + writer.errorString());
                add(name, image.size(), deep ? 16 : 8, noise ? "xorshift32-9e3779b9" : "gradient-v1");
            }
            if (noise && !deep) {
                require(image.pixel(0, 0) == qRgba(25, 70, 12, 255), QStringLiteral("Noise sentinel changed"));
                const QImage nav = image.copy(0, 0, 2048, 1536);
                const QString first = QStringLiteral("nav/nav-00.jpg");
                QImageWriter writer(dir.filePath(first), "jpg"); writer.setQuality(92);
                require(writer.write(nav), QStringLiteral("Navigation fixture encode failed"));
                add(first, nav.size(), 8, "noise-crop-3mp");
                for (int i = 1; i < 50; ++i) {
                    const QString name = QStringLiteral("nav/nav-%1.jpg").arg(i, 2, 10, QLatin1Char('0'));
                    require(QFile::copy(dir.filePath(first), dir.filePath(name)), QStringLiteral("Navigation fixture copy failed"));
                    add(name, nav.size(), 8, "noise-crop-3mp");
                }
            }
            if (noise && deep) {
                require(reinterpret_cast<const QRgba64*>(image.constScanLine(0))[0]
                            == qRgba64(17945, 20748, 21822, 65535), QStringLiteral("Deep noise sentinel changed"));
                for (int i = 0; i < 10; ++i) {
                    const QString name = QStringLiteral("burst/burst-%1.png").arg(i);
                    require(QFile::copy(dir.filePath("n16.png"), dir.filePath(name)), QStringLiteral("Burst fixture copy failed"));
                    add(name, image.size(), 16, "noise-12mp");
                }
            }
        }
    }
    require(QFileInfo(dir.filePath("n8.png")).size() > 5 * 1024 * 1024
                && QFileInfo(dir.filePath("n16.png")).size() > 20 * 1024 * 1024
                && QFileInfo(dir.filePath("n8.jpg")).size() > 4 * 1024 * 1024,
            QStringLiteral("Noise fixture is unexpectedly compressible"));
    writeJson(dir.filePath("fixture-manifest.json"), {{"schema", 1}, {"generator", "janus-perf-v2"},
        {"qtVersion", QString::fromLatin1(qVersion())}, {"createdAtUtc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
        {"entries", entries}, {"cacheSemantics", "Files were generated and verified; OS cache is uncontrolled, never disk-cold."}});
}

const QStringList& scenes() {
    static const QStringList value = {
        "decode/photo", "decode/jpeg-12MP", "decode/png8-12MP", "decode/png16-12MP", "decode/tiff16-12MP",
        "decode/jpeg-noise", "decode/png8-noise", "decode/png16-noise", "decode/tiff16-noise",
        "cache/open-miss-png16-noise", "cache/open-hit-png16-noise",
        "prefetch/settle-then-open-png16-noise", "prefetch/immediate-open-png16-noise",
        "nav/seq-50-app-cache-miss-3MP", "nav/seq-50-full-warm-upper-bound-3MP",
        "nav/seq-50-default-budget-prefetch-3MP", "nav/burst-10-12MP-converge",
        "display/rgba64-to-argb32", "display/rotate90-rgba64",
        "pyramid/rgba8-region", "pyramid/rgba16-region", "pyramid/rgba32f-region",
        "ipc/png-default-photo8", "ipc/png-fast-photo8",
        "ipc/png-default-noise8", "ipc/png-fast-noise8",
        "ipc/png-default-noise16", "ipc/png-fast-noise16",
        "ipc/png-default-matte16", "ipc/png-fast-matte16",
        "edit/resample-6mp-lanczos4-serial", "edit/resample-6mp-lanczos4-auto",
        "edit/resample-6mp-nearest-serial", "edit/resample-6mp-nearest-auto",
        "edit/rotate-6mp-45-serial", "edit/rotate-6mp-45-auto",
        "color/full-8bit", "color/full-16bit", "color/clarity-conv-8bit", "color/clarity-conv-16bit",
        "color/hsl8-worst-8bit", "color/hsl8-worst-16bit",
        "develop/full-8bit", "develop/full-16bit", "encode/prepare-tiff16-from16",
        "lut3d/17-8bit", "lut3d/17-16bit", "mosaic/gauss-center-16bit", "mosaic/gauss-full-16bit-s48",
        "export/png16-write", "export/png8-write", "export/png16-write-noise", "export/png8-write-noise",
        "imgkernel/clahe-12mp-8bit", "imgkernel/retinex-12mp-8bit",
        "display/hdr-pq16-cpu-tonemap", "display/lut3d-33-bake",
        "archive/cbz-300p-first-frame", "archive/cbz-300p-full-index",
        "codec/screenshot-png-vs-jxl-lossless",
        "codec/screenshot-png-lossless-1080p",
        "codec/screenshot-jxl-lossless-e1-1080p",
        "codec/screenshot-jxl-lossless-e2-1080p",
        "codec/screenshot-jxl-lossless-e3-1080p",
        "leak/open-close-png16-x300"
    };
    return value;
}
class BenchConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override { return values.value(key, fallback); }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

class Scenario final {
public:
    Scenario(QString fixtureRoot, QString output, QString id, int samples)
        : fixtures(std::move(fixtureRoot)), output(std::move(output)), id(std::move(id)), samples(samples),
          context(&base::Logger::instance(), &config) {
        context.registerBuiltinImageSources();
        doc = context.document();
        // Explicit process-local settings: no QSettings/session/registry state.
        doc->setCacheBudget(256LL * 1024 * 1024, 128LL * 1024 * 1024);
        doc->setDecodeThreads(2);
        doc->setViewportHint({}); // These scenarios measure frame availability, not UI paint.
    }

    void validateFixtures() {
        QFile manifest(fixtures.filePath("fixture-manifest.json"));
        require(manifest.open(QIODevice::ReadOnly), QStringLiteral("Missing fixture manifest; run --prepare-fixtures first"));
        const QByteArray bytes = manifest.readAll();
        QJsonParseError error;
        const auto object = QJsonDocument::fromJson(bytes, &error).object();
        require(error.error == QJsonParseError::NoError && object["schema"].toInt() == 1
                    && object["generator"].toString() == "janus-perf-v2", QStringLiteral("Unsupported fixture manifest"));
        manifestHash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
        const auto runnerHash = qgetenv("JANUS_BENCH_MANIFEST_SHA256");
        require(runnerHash.isEmpty() || runnerHash == manifestHash, QStringLiteral("Manifest changed after runner validation"));
        const auto entries = object["entries"].toArray();
        require(entries.size() == 69, QStringLiteral("Incomplete fixture set"));
        for (const auto& value : entries) {
            const auto entry = value.toObject();
            const QString relative = entry["path"].toString();
            require(!relative.isEmpty() && !QDir::isAbsolutePath(relative) && !relative.contains("..")
                        && !relative.contains('\\') && !manifestEntries.contains(relative), QStringLiteral("Invalid fixture path"));
            const QString path = fixtures.filePath(relative);
            require(QFileInfo(path).isFile() && QFileInfo(path).size() == qint64(entry["size"].toDouble())
                        && entry["width"].toInt() > 0 && entry["height"].toInt() > 0
                        && (entry["channelBits"].toInt() == 8 || entry["channelBits"].toInt() == 16),
                    QStringLiteral("Missing or invalid fixture: ") + relative);
            // Standalone use verifies hashes here; the runner does it in its
            // preparation process, outside every measured process/trace.
            if (runnerHash.isEmpty()) require(fileHash(path) == entry["sha256"].toString().toLatin1(),
                                              QStringLiteral("Fixture hash mismatch: ") + relative);
            manifestEntries.insert(relative, entry);
        }
    }
    QString path(const QString& name) const {
        require(manifestEntries.contains(name), QStringLiteral("Fixture not declared: ") + name);
        return fixtures.filePath(name);
    }
    QImage load(const QString& name, QImage::Format format) {
        base::PerfScope setup("benchmark.input.load");
        QImage image(path(name));
        require(!image.isNull(), QStringLiteral("Input decode failed: ") + name);
        image = image.convertToFormat(format);
        require(!image.isNull(), QStringLiteral("Input conversion failed: ") + name);
        return image;
    }
    QImage open(const QString& file) {
        auto stream = context.imageSources()->open(file);
        require(bool(stream), QStringLiteral("No decoder for fixture: ") + file);
        actualStreamTypes.insert(QString::fromLatin1(typeid(*stream).name()));
        auto image = stream->readFrame(0);
        require(!image.isNull(), QStringLiteral("Decoder returned an empty frame: ") + file);
        return image;
    }
    void waitFor(const std::function<bool()>& ready, const char* failure,
                 const std::function<bool()>& canBlockForEvents = [] { return true; }) {
        require(perf_wait::waitFor(ready, canBlockForEvents, 120000), QString::fromLatin1(failure));
    }
    void drain() {
        auto* d = diagnostics();
        waitFor([d] { return d->idleForDiagnostics(); }, "Timed out draining document work",
                [d] { return d->queuedDecodesForTest() > 0 || d->submittedDecodesForTest() > 0
                          || d->verifyInFlightForTest() > 0; });
    }
    void ready(const QString& file) {
        waitFor([&] { return doc->currentPath() == file && !doc->currentImage().isNull(); }, "Timed out waiting for requested frame");
    }
    QJsonObject stats() const {
        const auto s = diagnostics()->statsForTest();
        return {{"cacheHit", double(s.cacheHit)}, {"cacheMiss", double(s.cacheMiss)},
            {"decodeStarted", double(s.decodeStarted)}, {"decodeFinished", double(s.decodeFinished)},
            {"skipped", double(s.skipped)}, {"staleDropped", double(s.staleDropped)}};
    }
    void appendSample(double ms, const bench::MemSample& before, const bench::MemSample& held,
                      const bench::MemSample& released, const QJsonObject& extra = {}) {
        require(std::isfinite(ms) && ms >= 0, QStringLiteral("Invalid duration"));
        QJsonObject row = extra;
        row["index"] = raw.size(); row["elapsedMs"] = ms;
        row["before"] = memoryJson(before); row["held"] = memoryJson(held); row["released"] = memoryJson(released);
        raw.append(row); durations.push_back(ms);
    }
    void measure(const std::function<QImage()>& produce) {
        { base::PerfScope warm("benchmark.warmup"); require(!produce().isNull(), QStringLiteral("Warmup returned a null image")); }
        for (int i = 0; i < samples; ++i) {
            // Each result dies before the next invocation: no accidental extra
            // output frame alive while produce() allocates the next result.
            const auto before = bench::sampleMemory();
            QElapsedTimer timer; timer.start();
            QImage held;
            double ms = 0;
            {
                base::PerfScope scope("benchmark.operation");
                held = produce();
                ms = double(timer.nsecsElapsed()) / 1e6;
                require(!held.isNull(), QStringLiteral("Measured operation returned a null image"));
                base::perfCounter("benchmark.outputBytes", held.sizeInBytes(), scope.context());
            }
            const auto memoryHeld = bench::sampleMemory();
            const QJsonObject extra{{"outputWidth", held.width()}, {"outputHeight", held.height()},
                                   {"outputBytes", double(held.sizeInBytes())}};
            held = {};
            appendSample(ms, before, memoryHeld, bench::sampleMemory(), extra);
        }
    }

    void run() {
        if (id == "decode/photo") {
            measure([&] { return open(path("photo.jpg")); });
        } else if (id.startsWith("decode/")) {
            const bool noise = id.endsWith("noise");
            QString input = noise ? "n" : "g";
            if (id.contains("jpeg")) input += "8.jpg";
            else if (id.contains("png8")) input += "8.png";
            else if (id.contains("png16")) input += "16.png";
            else input += "16.tif";
            measure([&] { return open(path(input)); });
        } else if (id.startsWith("cache/") || id.startsWith("prefetch/")) runCache();
        else if (id.startsWith("nav/")) runNavigation();
        else if (id.startsWith("leak/")) runLeak();
        else runImageOperation();
        drain();
        require(!raw.isEmpty(), QStringLiteral("Scenario produced no measurements"));
    }

    QJsonObject finalize() {
        // Capture result() first: cache settings and session statistics describe
        // the workload, not this explicitly separate release phase.
        const auto before = bench::sampleMemory();
        const qint64 cacheBefore = doc->cacheUsedBytes();
        const qint64 currentBefore = doc->currentImage().sizeInBytes();
        QElapsedTimer total; total.start();
        qint64 closeAndDrainNs = 0, cacheClearNs = 0;
        {
            base::PerfScope finalize("benchmark.scene.finalize");
            base::perfCounter("benchmark.finalize.cacheBytes", cacheBefore, finalize.context());
            base::perfCounter("benchmark.finalize.currentImageBytes", currentBefore, finalize.context());
            {
                base::PerfScope close("benchmark.document.closeAndDrain");
                QElapsedTimer timer; timer.start();
                doc->close();
                drain();
                closeAndDrainNs = timer.nsecsElapsed();
            }
            {
                base::PerfScope clear("benchmark.document.clearCache");
                QElapsedTimer timer; timer.start();
                // setBudget clears all entries synchronously. Its minimum
                // configured budget is 1 KiB, so test actual retained bytes.
                doc->setCacheBudget(0, 0);
                cacheClearNs = timer.nsecsElapsed();
            }
            require(!doc->isOpen() && doc->currentPath().isEmpty() && doc->currentImage().isNull()
                        && !diagnostics()->currentPyramid() && doc->cacheUsedBytes() == 0
                        && diagnostics()->idleForDiagnostics(),
                    "Scenario retained document images, cache entries, or background work after finalization");
            base::perfCounter("benchmark.finalize.cacheBytes", 0, finalize.context());
            base::perfCounter("benchmark.finalize.currentImageBytes", 0, finalize.context());
        }
        const qint64 totalNs = total.nsecsElapsed();
        const auto released = bench::sampleMemory();
        base::perfInstant("benchmark.scene.imagesReleased");
        return {{"complete", true}, {"closeAndDrainNs", closeAndDrainNs}, {"cacheClearNs", cacheClearNs},
            {"totalNs", totalNs}, {"cacheBytesBefore", cacheBefore}, {"currentImageBytesBefore", currentBefore},
            {"cacheBytesAfter", doc->cacheUsedBytes()}, {"documentIdle", diagnostics()->idleForDiagnostics()},
            {"before", memoryJson(before)}, {"released", memoryJson(released)},
            {"boundary", "Document image/pyramid/cache references released before trace stop; CoreContext remains alive; allocator and thread memory may remain committed."}};
    }

    void runCache() {
        const QString file = path("n16.png");
        const bool hit = id.startsWith("cache/open-hit");
        const bool settle = id.startsWith("prefetch/settle");
        const bool immediate = id.startsWith("prefetch/immediate");
        if (hit) { require(doc->open(file), "Cache setup open failed"); ready(file); drain(); }
        for (int i = -1; i < samples; ++i) {
            doc->close(); drain();
            if (!hit) doc->invalidate(file);
            if (settle || immediate) doc->prefetch({file});
            if (settle) drain();
            const auto statsBefore = diagnostics()->statsForTest();
            const auto before = bench::sampleMemory();
            QElapsedTimer timer; timer.start();
            {
                base::PerfScope scope("benchmark.document.openToFrame");
                require(doc->open(file), "Cache open rejected"); ready(file);
            }
            const double ms = double(timer.nsecsElapsed()) / 1e6;
            const auto held = bench::sampleMemory();
            drain();
            const auto statsAfter = diagnostics()->statsForTest();
            require(!(hit || settle) || statsAfter.cacheHit == statsBefore.cacheHit + 1,
                    "Expected a settled application-cache hit");
            doc->close(); drain();
            if (i >= 0) appendSample(ms, before, held, bench::sampleMemory(),
                {{"cacheHitDelta", double(statsAfter.cacheHit - statsBefore.cacheHit)},
                 {"cacheMissDelta", double(statsAfter.cacheMiss - statsBefore.cacheMiss)}});
        }
    }
    void runNavigation() {
        const bool burst = id.contains("burst");
        const bool warm = id.contains("full-warm");
        const bool neighbors = id.contains("default-budget");
        QStringList paths;
        for (int i = 0; i < (burst ? 10 : 50); ++i)
            paths << path(burst ? QStringLiteral("burst/burst-%1.png").arg(i)
                               : QStringLiteral("nav/nav-%1.jpg").arg(i, 2, 10, QLatin1Char('0')));
        if (warm) {
            doc->setCacheBudget(1024LL * 1024 * 1024, 64LL * 1024 * 1024);
            doc->prefetch(paths); drain();
        }
        const int count = qMax(50, samples);
        for (int i = 0; i < count; ++i) {
            const QString file = burst ? paths.last() : paths[i % paths.size()];
            // Closing cancels neighbor prefetch. Continuous navigation must
            // keep that in-flight work eligible for promotion by open().
            if (!neighbors) doc->close();
            if (burst || (!warm && !neighbors)) {
                drain();
                for (const auto& p : (burst ? paths : QStringList{file})) doc->invalidate(p);
            }
            const auto prior = diagnostics()->statsForTest();
            const auto before = bench::sampleMemory();
            QElapsedTimer timer; timer.start();
            {
                base::PerfScope scope("benchmark.document.openToFrame");
                for (const auto& p : (burst ? paths : QStringList{file}))
                    require(doc->open(p), "Navigation request rejected");
                ready(file);
            }
            const double ms = double(timer.nsecsElapsed()) / 1e6;
            const auto held = bench::sampleMemory();
            const auto after = diagnostics()->statsForTest();
            require(!warm || after.cacheHit == prior.cacheHit + 1, "Full-warm upper-bound scene had a miss");
            appendSample(ms, before, held, held,
                {{"cacheHitDelta", double(after.cacheHit - prior.cacheHit)},
                 {"cacheMissDelta", double(after.cacheMiss - prior.cacheMiss)},
                 {"releaseSemantics", "Frame may remain retained by document/cache"}});
            if (neighbors) {
                QStringList prefetch;
                for (int n = 1; n <= 2 && i + n < count; ++n) prefetch << paths[(i + n) % paths.size()];
                doc->prefetch(prefetch);
            } else drain();
        }
    }
    void runLeak() {
        const QString file = path("g16.png");
        for (int i = 0; i < 5; ++i) open(file);
        struct LeakSample {
            double ms;
            bench::MemSample before, held, released;
        };
        std::array<LeakSample, 300> captured{};
        // Keep acquisition storage fixed and resident before the baseline.
        // These slots contain only numeric values; volatile zeroing touches
        // every byte so later slot writes cannot fault in fresh sample pages.
        auto* storage = reinterpret_cast<volatile unsigned char*>(captured.data());
        for (std::size_t i = 0; i < sizeof(captured); ++i) storage[i] = 0;
        const auto first = bench::sampleMemory();
        auto tailStart = first;
        for (int i = 0; i < 300; ++i) {
            if (i == 200) tailStart = bench::sampleMemory();
            const auto before = bench::sampleMemory();
            QElapsedTimer timer; timer.start();
            QImage image;
            { base::PerfScope scope("benchmark.leak.open"); image = open(file); }
            const double ms = double(timer.nsecsElapsed()) / 1e6;
            const auto held = bench::sampleMemory(); image = {};
            captured[std::size_t(i)] = {ms, before, held, bench::sampleMemory()};
        }
        const auto last = bench::sampleMemory();
        leakMetrics = {
            {"sampleRetention", "300 fixed native slots initialized and touched before the baseline; JSON and duration samples built after the final memory sample"},
            {"sampleRetentionBytes", qint64(sizeof(captured))},
            {"interpretation", "Process private-memory growth signal, including allocator and diagnostic retention; not proof of a decoder leak"}};
        if (first.supported && tailStart.supported && last.supported) {
            leakMetrics["totalPrivateMiBPerIteration"] = (last.privateMB - first.privateMB) / 300.0;
            leakMetrics["tailPrivateMiBPerIteration"] = (last.privateMB - tailStart.privateMB) / 100.0;
        }
        for (const auto& sample : captured)
            appendSample(sample.ms, sample.before, sample.held, sample.released);
    }
    void runImageOperation() {
        if (id.startsWith("ipc/png-")) {
            const bool fast = id.contains("-fast-"), deep = id.endsWith("16");
            const auto format = id.endsWith("matte16") ? QImage::Format_Grayscale16
                : deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32;
            QImage source = load(id.endsWith("photo8") ? "photo.jpg" : deep ? "n16.png" : "n8.png", format);
            source = source.copy(0, 0, std::min(1024, source.width()), std::min(1024, source.height()));
            const auto saved = QDir(output).filePath("ipc.png");
            measure([&] {
                {
                    base::PerfScope span("benchmark.png.encode_write", {}, source.sizeInBytes());
                    ai::detail::PerfImageSaveFile file(saved);
                    require(file.open(QIODevice::WriteOnly), "PNG IPC open failed");
                    QImageWriter writer(&file, "PNG");
                    // Qt 6.10 maps 11/100 to zlib level 1, without pixel loss.
                    if (fast) writer.setCompression(11);
                    require(writer.write(source) && file.commit(), "PNG IPC write failed");
                }
                base::perfCounter("benchmark.png.file_bytes", QFileInfo(saved).size());
                QImage decoded;
                {
                    base::PerfScope span("benchmark.png.read_decode");
                    ai::detail::PerfImageFile file(saved);
                    require(file.open(QIODevice::ReadOnly), "PNG IPC read failed");
                    QImageReader reader(&file, "PNG");
                    reader.setAutoTransform(false);
                    decoded = reader.read();
                    require(decoded.size() == source.size() && decoded.depth() == source.depth(),
                        "PNG IPC dimensions or precision changed");
                }
                return decoded;
            });
            return;
        }
        if (id.startsWith("pyramid/")) {
            const bool fp = id.contains("32f"), deep = fp || id.contains("16");
            const QImage source = load(deep ? "n16.png" : "n8.png", fp ? QImage::Format_RGBA32FPx4
                : deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
            const auto pyramid = core::makeMemoryPyramid(source);
            require(bool(pyramid), "Memory pyramid initialization failed");
            int position = 0;
            measure([&] {
                const int offset = (position++ % 4) * 64;
                const auto output = pyramid->readRegion(2, QRect(offset, offset, 512, 512));
                require(output.format() == source.format(), "Pyramid lost input precision");
                return output;
            });
            return;
        }
        if (id.startsWith("archive/cbz-300p-")) {
            // Generate a realistic 1200x1600 comic page JPEG (~180-240 KB/page -> ~60 MB 300-page CBZ)
            // outside the measurement stopwatch, and clean up extracted directories outside the stopwatch.
            QImage comicSrc = load("g8.jpg", QImage::Format_RGB32).scaled(
                1200, 1600, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            QByteArray pageBytes;
            {
                QBuffer jbuf(&pageBytes);
                require(jbuf.open(QIODevice::WriteOnly), "Cannot open comic JPEG buffer");
                QImageWriter jw(&jbuf, "jpg");
                jw.setQuality(85);
                require(jw.write(comicSrc), "Cannot encode comic JPEG fixture");
            }
            const QString cbzFile = QDir(output).filePath("setup_300p.cbz");
            buildDeflateCbzArchive(cbzFile, pageBytes, 300);
            const QStringList exts{QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("png")};

            if (id == "archive/cbz-300p-first-frame") {
                measure([&] {
                    QByteArray firstBytes;
                    QString displayPath;
                    int totalImages = 0;
                    const auto st = core::ZipCentralDirectory::extractSinglePageBytes(
                        cbzFile, exts, 0, firstBytes, &displayPath, &totalImages);
                    require(st == core::ArchiveOpenStatus::Ok && totalImages == 300,
                            "CBZ single-page extraction failed");
                    QImage decoded = QImage::fromData(firstBytes, "JPG");
                    require(!decoded.isNull(), "CBZ first-page JPEG decode failed");
                    return decoded;
                });
            } else {
                int runIdx = 0;
                QStringList createdDirs;
                measure([&] {
                    const QString destDir = QDir(output).filePath(QStringLiteral("cbz_extract_%1").arg(runIdx++));
                    require(QDir().mkpath(destDir), "Cannot create CBZ extract dir");
                    createdDirs.append(destDir);
                    QVector<core::ArchiveEntry> entries;
                    core::ArchiveScanSummary summary;
                    core::ArchiveOpenStatus status = core::ArchiveOpenStatus::Corrupt;
                    core::ArchiveBudget budget;
                    budget.minFreeDiskBytes = 0;
                    const auto outcome = core::ZipCentralDirectory::tryExtractAll(
                        cbzFile, destDir, exts, budget, {}, 0, entries, summary, status);
                    require(outcome == core::ZipExtractOutcome::Handled
                                && status == core::ArchiveOpenStatus::Ok
                                && entries.size() == 300,
                            "CBZ parallel full extraction failed");
                    QImage firstPage(entries.first().tempFilePath);
                    require(!firstPage.isNull(), "Extracted CBZ page decode failed");
                    return firstPage;
                });
                for (const QString& d : createdDirs) QDir(d).removeRecursively();
            }
            QFile::remove(cbzFile);
            return;
        }
        if (id.startsWith("codec/screenshot-")) {
            // Realistic 1920x1080 4-channel RGBA desktop window capture fixture (guiless QPainter):
            // transparent rounded corners (A==0 with non-zero RGB), 16-ring translucent drop shadow,
            // dark IDE gradient chrome, radial hero preview card, and anti-aliased UI token bars.
            constexpr int sw = 1920, sh = 1080;
            QImage shot(sw, sh, QImage::Format_RGBA8888);
            shot.fill(QColor(36, 41, 52, 0));
            const QRect winRect(24, 24, sw - 48, sh - 48);
            {
                QPainter p(&shot);
                p.setRenderHint(QPainter::Antialiasing, true);
                for (int r = 16; r >= 1; --r) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(QColor(10, 14, 22, (17 - r) * 7));
                    p.drawRoundedRect(winRect.adjusted(-r, -r + 4, r, r + 4), 12.0 + r * 0.5, 12.0 + r * 0.5);
                }
                QPainterPath clip;
                clip.addRoundedRect(winRect, 10.0, 10.0);
                p.setClipPath(clip);

                QLinearGradient bgGrad(winRect.topLeft(), winRect.bottomRight());
                bgGrad.setColorAt(0.0, QColor(22, 26, 35, 255));
                bgGrad.setColorAt(0.55, QColor(32, 39, 52, 255));
                bgGrad.setColorAt(1.0, QColor(18, 22, 30, 255));
                p.fillRect(winRect, bgGrad);
                p.fillRect(QRect(winRect.left(), winRect.top(), winRect.width(), 40), QColor(38, 44, 56, 255));

                const QRect heroRect(winRect.left() + 28, winRect.top() + 64, 860, sh - 160);
                QRadialGradient radial(heroRect.center(), 720.0);
                radial.setColorAt(0.0, QColor(74, 156, 232, 255));
                radial.setColorAt(0.45, QColor(138, 86, 204, 255));
                radial.setColorAt(1.0, QColor(28, 42, 68, 255));
                p.setPen(QPen(QColor(120, 175, 240, 180), 1.5));
                p.setBrush(radial);
                p.drawRoundedRect(heroRect, 10.0, 10.0);

                for (int rowIdx = 0, y = winRect.top() + 72; y < winRect.bottom() - 28; y += 22, ++rowIdx) {
                    int x = heroRect.right() + 28;
                    for (int tok = 0; tok < 7; ++tok) {
                        const int w = 36 + ((rowIdx * 31 + tok * 53) % 92);
                        if (x + w > winRect.right() - 24) break;
                        const QColor col = (tok % 3 == 0) ? QColor(112, 198, 252, 235)
                                         : ((tok % 3 == 1) ? QColor(220, 228, 240, 225)
                                                           : QColor(142, 220, 172, 230));
                        p.setPen(Qt::NoPen);
                        p.setBrush(col);
                        p.drawRoundedRect(QRectF(x, y, w, 10), 3.0, 3.0);
                        x += w + 12;
                    }
                }
            }
            for (int y = 0; y < 14; ++y) {
                uchar* row = shot.scanLine(y);
                for (int x = 0; x < 14; ++x) {
                    uchar* px = row + x * 4;
                    if (px[3] == 0) {
                        px[0] = uchar((x * 37 + y * 13 + 173) & 0xFF);
                        px[1] = uchar((x * 59 + y * 29 + 91) & 0xFF);
                        px[2] = uchar((x * 17 + y * 71 + 241) & 0xFF);
                    }
                }
            }

            if (id == "codec/screenshot-png-lossless-1080p") {
                measure([&] {
                    QByteArray pngBytes;
                    const auto st = core::JxlLosslessCodec::encodeLosslessPng(shot, pngBytes, 60);
                    require(st == core::JxlCodecStatus::Ok && !pngBytes.isEmpty(), "PNG lossless encode failed");
                    base::perfCounter("benchmark.screenshot.png_bytes", pngBytes.size());
                    return shot;
                });
            } else if (id == "codec/screenshot-png-vs-jxl-lossless") {
                QByteArray refPng;
                require(core::JxlLosslessCodec::encodeLosslessPng(shot, refPng, 60) == core::JxlCodecStatus::Ok,
                        "Reference PNG lossless encode failed");
                measure([&] {
                    core::JxlEncodeOptions opts;
                    opts.effort = 2;
                    opts.keepInvisibleRgb = true;
                    const auto enc = core::JxlLosslessCodec::encodeForArchive(
                        shot, core::ScreenshotArchiveFormat::LosslessJxl, opts, /*allowPngFallback=*/true);
                    require(enc.ok() && !enc.bytes.isEmpty(), "Archive encode failed");
                    base::perfCounter("benchmark.screenshot.png_bytes", refPng.size());
                    base::perfCounter("benchmark.screenshot.archive_bytes", enc.bytes.size());
                    QImage roundtrip;
                    if (enc.actualFormat == core::ScreenshotArchiveFormat::LosslessJxl) {
                        require(core::JxlLosslessCodec::decodeJxlToRgba(enc.bytes, roundtrip)
                                    == core::JxlCodecStatus::Ok,
                                "JXL decode failed");
                    } else {
                        require(core::JxlLosslessCodec::decodePngToRgba(enc.bytes, roundtrip)
                                    == core::JxlCodecStatus::Ok,
                                "PNG fallback decode failed");
                    }
                    require(roundtrip.size() == shot.size()
                                && std::memcmp(roundtrip.constScanLine(0), shot.constScanLine(0), size_t(sw * 4)) == 0,
                            "Lossless roundtrip mismatch on transparent row 0");
                    return roundtrip;
                });
            } else {
                const int effort = id.contains("-e1-") ? 1 : (id.contains("-e3-") ? 3 : 2);
                measure([&] {
                    core::JxlEncodeOptions opts;
                    opts.effort = effort;
                    opts.keepInvisibleRgb = true;
                    const auto enc = core::JxlLosslessCodec::encodeForArchive(
                        shot, core::ScreenshotArchiveFormat::LosslessJxl, opts, /*allowPngFallback=*/true);
                    require(enc.ok() && !enc.bytes.isEmpty(), "JXL lossless encode failed");
                    base::perfCounter("benchmark.screenshot.jxl_bytes", enc.bytes.size());
                    return shot;
                });
            }
            return;
        }
        if (id.startsWith("imgkernel/")) {
            const QImage src8 = load("n8.png", QImage::Format_ARGB32);
            if (id == "imgkernel/clahe-12mp-8bit") {
                measure([&] { return imgkernel::claheLab(src8, 2.0, QSize(8, 8)); });
            } else {
                measure([&] { return imgkernel::ssr(src8, 80.0); });
            }
            return;
        }
        if (id == "display/hdr-pq16-cpu-tonemap") {
            QImage pq16 = load("n16.png", QImage::Format_RGBA64);
            pq16.setColorSpace(QColorSpace(QColorSpace::Bt2100Pq));
            core::DisplayProfileInfo monitor;
            monitor.colorSpace = QColorSpace(QColorSpace::DisplayP3);
            monitor.customIcc = true;
            core::DisplayColorSettings settings;
            settings.iccEnabled = true;
            settings.hdrToneMapToSdr = true;
            settings.hdrToneMapMode = core::ToneMapMode::Aces;
            measure([&] { return core::convertImageForDisplay(pq16, monitor, settings); });
            return;
        }
        if (id == "display/lut3d-33-bake") {
            core::DisplayProfileInfo monitor;
            monitor.colorSpace = QColorSpace(QColorSpace::DisplayP3);
            monitor.customIcc = true;
            core::DisplayColorSettings settings;
            settings.iccEnabled = true;
            settings.hdrToneMapToSdr = true;
            settings.hdrToneMapMode = core::ToneMapMode::Aces;
            int step = 0;
            measure([&] {
                core::FloatPreviewOptions opts;
                opts.exposureEv = float((step++ % 16) + 1) * 0.001f; // bypass 4-entry LUT cache to measure real bake
                const auto lut = core::bakeDisplayColorLut3D(
                    QColorSpace(QColorSpace::Bt2020), core::HdrTransfer::LinearFloat, settings, monitor, opts);
                require(!lut.isIdentity && lut.rgba16fBytes.size() == lut.kStripWidth * lut.kStripHeight * 8,
                        "3D LUT bake payload mismatch");
                QImage strip(lut.kStripWidth, lut.kStripHeight, QImage::Format_RGBA64);
                std::memcpy(strip.bits(), lut.rgba16fBytes.constData(), size_t(lut.rgba16fBytes.size()));
                return strip;
            });
            return;
        }
        const bool deep = id.contains("16bit") || id.contains("rgba64") || id.contains("from16") || id.contains("png16");
        const bool noise = id.startsWith("edit/") || id.endsWith("noise");
        const QImage source = load(QString(noise ? "n" : "g") + (deep ? "16.png" : "8.png"),
                                   deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
        if (id.startsWith("display/")) {
            measure([&] {
                if (id.contains("to-argb32")) return source.convertToFormat(QImage::Format_ARGB32);
                QTransform t; t.rotate(90); return source.transformed(t, Qt::FastTransformation);
            });
        } else if (id.startsWith("edit/")) {
            const QImage src = source.copy(0, 0, 3000, 2000);
            const int workers = id.endsWith("serial") ? 1 : 0;
            if (id.contains("resample")) {
                const auto kernel = id.contains("nearest") ? imgkernel::Kernel::Nearest : imgkernel::Kernel::Lanczos4;
                const QImage premul = src.convertToFormat(QImage::Format_ARGB32_Premultiplied);
                measure([&] { return imgkernel::resample(premul, QSize(1500, 1000), kernel, workers); });
            } else {
                const QPointF center(src.width() / 2.0, src.height() / 2.0);
                const double a = std::sqrt(0.5);
                const QSize size(int(std::ceil(src.width() * a + src.height() * a - 1e-9)),
                                 int(std::ceil(src.width() * a + src.height() * a - 1e-9)));
                const QPointF shift(size.width() / 2.0 - center.x(), size.height() / 2.0 - center.y());
                measure([&] { return imgkernel::rotateLanczos(src, 45.0, size, center, shift, workers); });
            }
        } else if (id.startsWith("color/")) {
            auto params = id.contains("hsl8") ? hsl8WorstParams() : fullColorParams();
            if (id.contains("clarity")) { params = {}; params.clarity = 50; }
            measure([&] { return color_adjust::apply(source, params); });
        } else if (id.startsWith("develop/")) {
            measure([&] { return convert_engine::develop(source, fullDevelopParams()); });
        } else if (id.startsWith("encode/")) {
            measure([&] { return convert_engine::prepareForEncode(source, "tiff", 16, "sRGB"); });
        } else if (id.startsWith("lut3d/")) {
            filters::Lut3D lut;
            QString cube = QStringLiteral("LUT_3D_SIZE 17\n");
            for (int b = 0; b < 17; ++b) for (int g = 0; g < 17; ++g) for (int r = 0; r < 17; ++r)
                cube += QStringLiteral("%1 %2 %3\n").arg(1.0 - r / 16.0).arg(g / 16.0).arg(b / 16.0);
            require(lut.loadFromCubeText(cube), "LUT fixture is invalid");
            measure([&] { return lut.apply(source, 1.0); });
        } else if (id.startsWith("mosaic/")) {
            const bool full = id.contains("full");
            const QRect region = full ? source.rect() : QRect(kW / 4, kH / 4, kW / 2, kH / 2);
            measure([&] { return mosaic::applyRegion(source, region, mosaic::Style::GaussianBlur, full ? 48 : 24); });
        } else if (id.startsWith("export/")) {
            int number = 0;
            require(QDir(output).mkpath("exports"), "Cannot create export directory");
            measure([&] {
                const QString saved = core::QuickSaver::save(source, QDir(output).filePath("exports"),
                    QStringLiteral("image-%1").arg(number++), "png");
                require(!saved.isEmpty() && QFileInfo(saved).size() > 0, "Export failed");
                return source; // Already-owned source; no fake successful 1x1 result.
            });
        } else require(false, QStringLiteral("Unimplemented scenario: ") + id);
    }
    QJsonObject result() const {
        const auto summary = bench::summarize(durations);
        QJsonArray streamTypes; for (const auto& name : actualStreamTypes) streamTypes.append(name);
        QJsonObject settings{{"frameCacheBytes", double(doc->cacheBudgetBytes())}, {"decodeThreads", diagnostics()->decodeThreadsForTest()},
            {"heavyWorkLimit", base::heavyWorkLimit()}, {"nestedWorkerLimit", base::nestedWorkerLimit()},
            {"precisionPipeline", true}, {"viewportHint", "full-resolution"}, {"settingsSource", "isolated in-memory defaults"}};
        return {{"schema", 2}, {"complete", true}, {"scene", id}, {"sampleCount", raw.size()},
            {"timingBoundary", id.startsWith("nav/") || id.startsWith("cache/") || id.startsWith("prefetch/")
                 ? "request-to-document-frame; excludes paint; OS cache uncontrolled" : "operation-return; output release excluded"},
            {"fixtureManifestSha256", QString::fromLatin1(manifestHash)}, {"samples", raw},
            {"summary", QJsonObject{{"minMs", summary.minimum}, {"medianMs", summary.median},
                {"p95Ms", raw.size() >= 50 ? QJsonValue(summary.p95) : QJsonValue(QJsonValue::Null)}, {"maxMs", summary.maximum}}}, {"settings", settings},
            {"sessionStats", stats()}, {"registeredBackends", QJsonArray::fromStringList(context.imageSources()->sourceNames())},
            {"observedStreamTypes", streamTypes}, {"leak", leakMetrics},
            {"qtVersion", QString::fromLatin1(qVersion())}, {"qtBuild", QStringLiteral(QT_VERSION_STR)},
            {"logicalCpuCount", QThread::idealThreadCount()}, {"processId", double(QCoreApplication::applicationPid())},
            {"platform", QSysInfo::prettyProductName()}, {"buildAbi", QSysInfo::buildAbi()}};
    }
    void save(const QJsonObject& report) const {
        writeJson(QDir(output).filePath("result.json"), report);
        QSaveFile file(QDir(output).filePath("samples.csv"));
        require(file.open(QIODevice::WriteOnly | QIODevice::Text), "Cannot write samples CSV");
        QTextStream stream(&file);
        stream << "scene,index,elapsed_ms,before_private_mib,held_private_mib,released_private_mib\n";
        for (const auto& value : raw) {
            const auto sample = value.toObject();
            stream << id << ',' << sample["index"].toInt() << ',' << sample["elapsedMs"].toDouble();
            for (const auto* key : {"before", "held", "released"}) {
                const auto memory = sample[key].toObject();
                stream << ',' << (memory["supported"].toBool() ? QString::number(memory["privateMiB"].toDouble(), 'g', 14) : "n/a");
            }
            stream << '\n';
        }
        stream.flush(); require(file.commit(), "Incomplete samples CSV");
    }
private:
    QDir fixtures;
    QString output, id;
    int samples;
    BenchConfig config;
    core::CoreContext context;
    core::IDocumentSession* doc = nullptr;
    core::DocumentSession* diagnostics() const { return static_cast<core::DocumentSession*>(doc); }
    QHash<QString, QJsonObject> manifestEntries;
    QByteArray manifestHash;
    QSet<QString> actualStreamTypes;
    QJsonArray raw;
    QJsonObject leakMetrics;
    std::vector<double> durations;
};
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    base::capGlobalThreadPool();
    QCommandLineParser parser;
    parser.setApplicationDescription("Isolated JanusPic benchmarks. Run scripts/run-perf.py for a complete manifest and process-isolated matrix.");
    parser.addHelpOption();
    parser.addOption(QCommandLineOption(QStringLiteral("photo-source"), QStringLiteral("JPEG photograph included during fixture preparation."), QStringLiteral("file")));
    parser.addOption(QCommandLineOption(QStringLiteral("prepare-fixtures"), QStringLiteral("Generate immutable inputs in a new directory, then exit."), QStringLiteral("directory")));
    parser.addOption(QCommandLineOption(QStringLiteral("list-scenes"), QStringLiteral("Print supported scene IDs as JSON, then exit.")));
    parser.addOption(QCommandLineOption(QStringLiteral("fixtures"), QStringLiteral("Prepared fixture directory."), QStringLiteral("directory")));
    parser.addOption(QCommandLineOption(QStringLiteral("scene"), QStringLiteral("Exactly one scene ID."), QStringLiteral("id")));
    parser.addOption(QCommandLineOption(QStringLiteral("output"), QStringLiteral("New scene output directory."), QStringLiteral("directory")));
    parser.addOption(QCommandLineOption(QStringLiteral("samples"), QStringLiteral("Operation samples; navigation has at least 50."), QStringLiteral("count"), QStringLiteral("50")));
    parser.process(app);
    QString output;
    bool tracing = false;
    try {
        if (parser.isSet("prepare-fixtures")) { prepareFixtures(parser.value("prepare-fixtures"), parser.value("photo-source")); return 0; }
        if (parser.isSet("list-scenes")) {
            QTextStream(stdout) << QJsonDocument(QJsonArray::fromStringList(scenes())).toJson(QJsonDocument::Compact) << '\n';
            return 0;
        }
        const QString id = parser.value("scene");
        require(scenes().contains(id), "Missing or unknown --scene; use --list-scenes");
        require(parser.isSet("fixtures") && parser.isSet("output"), "--fixtures and --output are required");
        bool valid = false; const int samples = parser.value("samples").toInt(&valid);
        require(valid && samples >= 1 && samples <= 1000, "--samples must be 1..1000");
        output = QDir(parser.value("output")).absolutePath();
        require(QDir().mkpath(output), "Cannot create output directory");
        require(!QFileInfo::exists(QDir(output).filePath("result.json")), "Refusing to replace an existing result");
        Scenario scenario(parser.value("fixtures"), output, id, samples);
        scenario.validateFixtures();
        if (qgetenv("JANUS_PERF_DISABLE") != "1") {
            base::PerfOptions options; options.outputDirectory = QDir(output).filePath("trace");
            options.compressedTimeline = qEnvironmentVariable("JANUS_PERF_COMPRESS_TIMELINE") == "1";
            options.role = "benchmark"; options.sampleIntervalMs = 10;
            tracing = base::perfStart(options);
            require(tracing, "Trace startup failed; use JANUS_PERF_DISABLE=1 only for an explicit overhead comparison");
        }
        scenario.run();
        auto report = scenario.result();
        report["finalization"] = scenario.finalize();
        if (tracing) {
            const auto trace = base::perfStop(); tracing = false;
            require(trace.complete && trace.error.isEmpty() && !trace.overflow && !trace.droppedEvents,
                    QStringLiteral("Incomplete diagnostic trace: ") + trace.error);
            report["trace"] = QJsonObject{{"enabled", true}, {"raw", trace.rawPath}, {"trace", trace.tracePath},
                                          {"summary", trace.summaryPath}, {"intervalMs", 10}};
        } else report["trace"] = QJsonObject{{"enabled", false}, {"reason", "JANUS_PERF_DISABLE=1"}};
        scenario.save(report);
        QTextStream(stdout) << "Completed " << id << ": " << QDir(output).filePath("result.json") << '\n';
        return 0;
    } catch (const std::exception& error) {
        if (tracing) base::perfStop();
        QTextStream(stderr) << "BENCHMARK FAILED: " << error.what() << '\n';
        if (!output.isEmpty()) {
            try { writeJson(QDir(output).filePath("failure.json"), {{"schema", 2}, {"complete", false},
                             {"error", QString::fromUtf8(error.what())}}); } catch (...) {}
        }
        return 2;
    }
}
