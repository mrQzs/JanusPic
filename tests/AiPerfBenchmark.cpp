#include "janus/ai/ModelStore.h"
#include "janus/ai/SuperResolution.h"
#include "janus/ai/Inpainting.h"
#include "janus/base/PerfTrace.h"
#include "janus/base/ThreadPoolTuning.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <algorithm>
#include <future>

namespace {
using namespace janus;
bool prepare(const QString& assets, const QString& root) {
    if (!QDir().mkpath(root)) return false;
    const auto copy = [](const QString& source, const QString& target) {
        return QFileInfo::exists(target) || (QDir().mkpath(QFileInfo(target).absolutePath())
            && QFile::copy(source, target));
    };
    for (auto id : {ai::ModelId::PortraitMatting, ai::ModelId::GeneralMatting,
                   ai::ModelId::SuperResolution, ai::ModelId::Inpainting}) {
        const auto& spec = ai::modelSpec(id);
        if (!copy(QDir(assets).filePath(spec.asset.fileName), ai::modelPath(id, root))) return false;
        // Installation uses the already audited archive. Never fetch assets in
        // a benchmark preparation pass, or include installation in run timing.
        const auto archive = QDir(root).filePath(QStringLiteral("runtime-download.zip"));
        if (!ai::status(id, root).available
            && !copy(QDir(assets).filePath(ai::runtimeSpec().archive.fileName), archive)) return false;
        if (!ai::status(id, root).available) {
            QFile archiveFile(archive);
            QCryptographicHash hash(QCryptographicHash::Sha256);
            if (!archiveFile.open(QIODevice::ReadOnly) || !hash.addData(&archiveFile)
                || hash.result().toHex() != ai::runtimeSpec().archive.sha256.toLatin1().toLower()) return false;
            QFile modelFile(ai::modelPath(id, root));
            hash.reset();
            if (!modelFile.open(QIODevice::ReadOnly) || !hash.addData(&modelFile)
                || hash.result().toHex() != spec.asset.sha256.toLatin1().toLower()) return false;
            const auto installed = ai::install(id, nullptr, root);
            if (!installed.succeeded()) { qCritical().noquote() << installed.error; return false; }
        }
        const auto verified = ai::verify(id, nullptr, root);
        if (!verified.succeeded()) { qCritical().noquote() << verified.error; return false; }
    }
    return true;
}
QString pixelHash(const QImage& image) {
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const qsizetype rowBytes = (qsizetype(image.width()) * image.depth() + 7) / 8;
    for (int y = 0; y < image.height(); ++y)
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(image.constScanLine(y)), rowBytes));
    return QString::fromLatin1(hash.result().toHex());
}
bool saveJson(const QString& path, const QJsonObject& object) {
    QSaveFile file(path);
    const auto bytes = QJsonDocument(object).toJson();
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.size() == 4 && arguments[1] == QStringLiteral("--prepare"))
        return prepare(arguments[2], arguments[3]) ? 0 : 1;
    if (arguments.size() != 6 || arguments[1] != QStringLiteral("--run")) {
        qCritical("--prepare <audited-assets> <model-root> | --run <portrait|general|upscale2|upscale4|inpaint> <model-root> <photo> <output-dir>");
        return 2;
    }
    const QString operation = arguments[2], root = arguments[3], out = arguments[5];
    if (!QStringList{QStringLiteral("portrait"), QStringLiteral("general"), QStringLiteral("upscale2"),
                     QStringLiteral("upscale4"), QStringLiteral("inpaint")}.contains(operation)) return 2;
    if (!QDir().mkpath(out) || QFileInfo::exists(QDir(out).filePath(QStringLiteral("result.json")))) return 2;
    QImage source(arguments[4]);
    if (source.isNull()) { qCritical("Input image unavailable"); return 1; }
    if (operation.startsWith(QStringLiteral("upscale")))
        source = source.scaled(320, 192, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    else if (operation == QStringLiteral("inpaint"))
        source = source.scaled(512, 512, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    source = source.convertToFormat(QImage::Format_ARGB32);
    QImage mask(512, 512, QImage::Format_Grayscale8);
    mask.fill(0);
    for (int y = 192; y < 320; ++y) std::fill(mask.scanLine(y) + 192, mask.scanLine(y) + 320, uchar(255));
    const QString sourceHash = pixelHash(source);
    base::PerfOptions options;
    options.compressedTimeline = qEnvironmentVariable("JANUS_PERF_COMPRESS_TIMELINE") == "1";
    options.outputDirectory = QDir(out).filePath(QStringLiteral("trace"));
    options.role = QStringLiteral("ai-benchmark");
    options.sampleIntervalMs = 10;
    qputenv("JANUS_PERF_MODE", "test"); // Inherit the same sampling cadence in the helper.
    const bool tracing = qEnvironmentVariableIntValue("JANUS_PERF_DISABLE") != 1;
    if (tracing && !base::perfStart(options)) { qCritical("Unable to start diagnostics"); return 1; }
    QImage output;
    ai::Result result;
    QElapsedTimer timer;
    timer.start();
    try {
        auto future = std::async(std::launch::async, [&] {
            if (operation == QStringLiteral("portrait") || operation == QStringLiteral("general")) {
                auto r = ai::inferMatte(source, operation == QStringLiteral("portrait")
                    ? ai::ModelId::PortraitMatting : ai::ModelId::GeneralMatting, nullptr, root);
                output = std::move(r.matte); return static_cast<ai::Result>(r);
            }
            if (operation == QStringLiteral("inpaint")) {
                auto r = ai::inpaintImage(source, mask, nullptr, root);
                output = std::move(r.image); return static_cast<ai::Result>(r);
            }
            auto r = ai::upscaleImage(source, operation.endsWith(QLatin1Char('2')) ? 2 : 4, nullptr, {}, root);
            output = std::move(r.image); return static_cast<ai::Result>(r);
        });
        result = future.get();
    } catch (...) { result.error = QStringLiteral("unexpected_exception"); }
    const double milliseconds = double(timer.nsecsElapsed()) / 1e6;
    const bool success = result.succeeded() && !output.isNull();
    const QString outputHash = success ? pixelHash(output) : QString{};
    const QSize outputSize = output.size();
    const int outputFormat = int(output.format());
    base::perfCounter("benchmark.ai.output_holder_bytes", output.sizeInBytes());
    output = {}; source = {}; mask = {};
    base::perfCounter("benchmark.ai.output_holder_bytes", 0);
    base::perfInstant("benchmark.ai.images_released");
    const auto report = base::perfStop();
    const bool traceOkay = !tracing || (report.complete && report.error.isEmpty()
        && !report.overflow && report.droppedEvents == 0);
    QJsonObject json{{QStringLiteral("schema"), 1}, {QStringLiteral("operation"), operation},
        {QStringLiteral("success"), success}, {QStringLiteral("cancelled"), result.cancelled},
        {QStringLiteral("error"), result.error}, {QStringLiteral("milliseconds"), milliseconds},
        {QStringLiteral("sample_count"), 1}, {QStringLiteral("cache_state"), QStringLiteral("os-file-cache-uncontrolled;new-worker-and-session")},
        {QStringLiteral("model_threads"), base::nestedWorkerLimit()},
        {QStringLiteral("source_pixel_sha256"), sourceHash},
        {QStringLiteral("output_pixel_sha256"), outputHash},
        {QStringLiteral("output_width"), outputSize.width()}, {QStringLiteral("output_height"), outputSize.height()},
        {QStringLiteral("output_format"), outputFormat},
        {QStringLiteral("timing_boundary"), "client call through worker exit; excludes output hashing and release"},
        {QStringLiteral("trace_enabled"), tracing}, {QStringLiteral("trace_overflow"), report.overflow},
        {QStringLiteral("trace_dropped_events"), qint64(report.droppedEvents)},
        {QStringLiteral("trace_complete"), report.complete}, {QStringLiteral("trace_error"), report.error},
        {QStringLiteral("trace_path"), report.tracePath}};
    if (!saveJson(QDir(out).filePath(QStringLiteral("result.json")), json)) return 1;
    qInfo().noquote() << QJsonDocument(json).toJson(QJsonDocument::Compact);
    return success && traceOkay ? 0 : 1;
}
