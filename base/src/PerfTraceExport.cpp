#include "PerfTraceExport.h"
#include "PerfTraceBatch.h"
#include "PerfTraceGzip.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QStringList>
#include <algorithm>
#include <limits>
#include <optional>

namespace janus::base::perf_detail {
namespace {
struct Summary {
    QString kind, name, outcome, instance, unit;
    qint64 pid = 0, count = 0, unavailable = 0;
    qint64 totalNs = 0, minNs = std::numeric_limits<qint64>::max(), maxNs = 0, bytes = 0;
    qint64 first = 0, last = 0, min = std::numeric_limits<qint64>::max(), max = std::numeric_limits<qint64>::min();
    qint64 firstNs = 0, lastNs = 0;
};
using Summaries = QMap<QString, Summary>;
constexpr qsizetype MaxSummaries = 1024;
QString number(qint64 n) { return QString::number(n); }
QByteArray csvRow(const QStringList& columns) {
    QByteArray row;
    for (const auto& column : columns) {
        if (!row.isEmpty()) row += ',';
        auto text = column.toUtf8(); text.replace("\"", "\"\"");
        row += '"'; row += text; row += '"';
    }
    return row + '\n';
}
Summary* findSummary(Summaries& summaries, const QString& kind, const QString& name,
                     qint64 pid, const QString& outcome, const QString& instance, PerfReport& report) {
    const auto key = kind + QChar(0x1f) + name + QChar(0x1f) + number(pid) + QChar(0x1f) + outcome + QChar(0x1f) + instance;
    auto found = summaries.find(key);
    if (found != summaries.end()) return &found.value();
    if (summaries.size() >= MaxSummaries) { report.overflow = true; return nullptr; }
    Summary value;
    value.kind = kind; value.name = name; value.pid = pid; value.outcome = outcome; value.instance = instance;
    return &summaries.insert(key, value).value();
}
void addValue(Summaries& summaries, const QString& kind, const QString& name, const QJsonValue& value,
              qint64 timestampNs, qint64 pid, const QString& instance, const QString& unit, PerfReport& report) {
    auto* s = findSummary(summaries, kind, name, pid, {}, instance, report);
    if (!s) return;
    s->unit = unit;
    if (!value.isDouble()) { ++s->unavailable; return; }
    const auto n = value.toInteger();
    // Writer-direct periodic samples and queued registration/final samples can
    // arrive out of order. Equal timestamps retain file order as a tie-breaker.
    if (!s->count || timestampNs < s->firstNs) { s->first = n; s->firstNs = timestampNs; }
    if (!s->count || timestampNs >= s->lastNs) { s->last = n; s->lastNs = timestampNs; }
    s->min = std::min(s->min, n); s->max = std::max(s->max, n); ++s->count;
}
QJsonObject traceEvent(const QJsonObject& raw) {
    const auto kind = raw.value("kind").toString();
    QJsonObject args{{"operationId", raw.value("operationId")}, {"parentId", raw.value("parentId")}};
    QJsonObject event{{"name", raw.value("name")}, {"cat", "janus"}, {"pid", raw.value("pid")},
        {"tid", raw.value("tid").toInteger()}, {"ts", raw.value("timestampNs").toDouble() / 1000.0}};
    if (kind == "scope") {
        event.insert("ph", "X"); event.insert("dur", raw.value("durationNs").toDouble() / 1000.0);
        args.insert("bytes", raw.value("bytes")); args.insert("outcome", raw.value("outcome"));
    } else if (kind == "counter") {
        event.insert("ph", "C"); args.insert("value", raw.value("value"));
    } else {
        event.insert("ph", "i"); event.insert("s", "t"); args.insert("value", raw.value("value"));
        if (kind == "scope_begin") args.insert("stageState", "begin");
    }
    event.insert("args", args);
    return event;
}
} // namespace

void exportTrace(PerfReport& report, qint64 maxOutputBytes, bool compressedTimeline) noexcept {
    try {
        QFile input(report.rawPath), trace(report.tracePath), csv(report.summaryPath);
        if (!input.open(QIODevice::ReadOnly) || !trace.open(QIODevice::WriteOnly | QIODevice::NewOnly)
            || !csv.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            report.error = QStringLiteral("trace_export_open_failed"); report.complete = false; return;
        }
        const qint64 csvBudget = std::min(qint64(1024 * 1024), maxOutputBytes / 8);
        const qint64 traceBudget = maxOutputBytes - input.size() - csvBudget;
        bool traceFull = false, firstEvent = true, writeFailed = false;
        auto write = [&](QFile& file, const QByteArray& bytes) {
            if (file.write(bytes) != bytes.size()) writeFailed = true;
        };
        std::optional<TraceGzipWriter> gzip;
        if (compressedTimeline) gzip.emplace(trace, traceBudget);
        auto writeTimeline = [&](const QByteArray& bytes, bool tail = false) {
            if (!gzip) { write(trace, bytes); return !writeFailed; }
            const bool accepted = gzip->append(bytes, tail ? 0 : 512);
            if (gzip->overflowed()) report.overflow = true;
            if (gzip->failed()) writeFailed = true;
            return accepted;
        };
        if (!writeTimeline("{\"displayTimeUnit\":\"ms\",\"traceEvents\":[")) {
            report.error = QStringLiteral("trace_export_header_failed"); report.complete = false; return;
        }
        auto emitEvent = [&](const QJsonObject& object) {
            if (traceFull) return;
            auto encoded = QJsonDocument(object).toJson(QJsonDocument::Compact);
            if (!gzip && trace.pos() + encoded.size() + 512 > traceBudget) {
                traceFull = true; report.overflow = true; return;
            }
            if (!firstEvent) encoded.prepend(',');
            if (!writeTimeline(encoded)) { traceFull = true; return; }
            firstEvent = false;
        };
        Summaries summaries;
        bool sawFooter = false;
        QByteArray batch;
        qsizetype batchPosition = 0;
        while (batchPosition < batch.size() || !input.atEnd()) {
            QByteArray line;
            const bool insideBatch = batchPosition < batch.size();
            if (insideBatch) {
                const auto end = batch.indexOf('\n', batchPosition);
                if (end < 0 || end - batchPosition + 1 > TraceRecordLimit) {
                    report.complete = false; report.error = QStringLiteral("trace_batch_invalid"); break;
                }
                line = batch.mid(batchPosition, end - batchPosition + 1);
                batchPosition = end + 1;
            } else {
                line = input.readLine(TraceLineLimit + 1);
            }
            if (line.size() > TraceLineLimit || !line.endsWith('\n')) {
                report.complete = false; report.error = QStringLiteral("trace_raw_incomplete"); break;
            }
            QJsonParseError parse;
            const auto document = QJsonDocument::fromJson(line, &parse);
            if (parse.error != QJsonParseError::NoError || !document.isObject()) {
                report.complete = false; report.error = QStringLiteral("trace_raw_invalid"); break;
            }
            const auto raw = document.object();
            const auto kind = raw.value("kind").toString();
            if (kind == "batch") {
                if (insideBatch || !decodeTraceBatch(raw, batch)) {
                    report.complete = false; report.error = QStringLiteral("trace_batch_invalid"); break;
                }
                batchPosition = 0;
                continue;
            }
            if (line.size() > TraceRecordLimit) {
                report.complete = false; report.error = QStringLiteral("trace_raw_invalid"); break;
            }
            const auto pid = raw.value("pid").toInteger();
            const auto timestamp = raw.value("timestampNs").toDouble() / 1000.0;
            if (kind == "header") {
                emitEvent({{"ph", "M"}, {"name", "process_name"}, {"pid", pid}, {"tid", 0},
                    {"args", QJsonObject{{"name", raw.value("role")}}}});
            } else if (kind == "scope") {
                emitEvent(traceEvent(raw));
                auto* summary = findSummary(summaries, "scope", raw.value("name").toString(), pid,
                    raw.value("outcome").toString(), {}, report);
                if (summary) {
                    const auto duration = raw.value("durationNs").toInteger();
                    ++summary->count; summary->totalNs += duration; summary->bytes += raw.value("bytes").toInteger();
                    summary->minNs = std::min(summary->minNs, duration); summary->maxNs = std::max(summary->maxNs, duration);
                }
            } else if (kind == "counter" || kind == "instant" || kind == "scope_begin") {
                emitEvent(traceEvent(raw));
                if (kind != "scope_begin")
                    addValue(summaries, kind, raw.value("name").toString(), raw.value("value"),
                        raw.value("timestampNs").toInteger(), pid, {}, "value", report);
            } else if (kind == "sample") {
                QJsonObject counters;
                const auto instance = raw.value("creationTime100ns").toString();
                for (const auto* key : {"privateBytes", "workingSetBytes", "lifetimePeakPrivateBytes", "lifetimePeakWorkingSetBytes",
                         "user100ns", "kernel100ns", "ioReadBytes", "ioWriteBytes", "ioOtherBytes",
                         "ioReadOperations", "ioWriteOperations", "ioOtherOperations"}) {
                    const QString name = QString::fromLatin1(key);
                    const auto value = raw.value(name);
                    if (value.isDouble()) counters.insert(name, value);
                    addValue(summaries, "process", name, value,
                        raw.value("capturedNs").toInteger(raw.value("timestampNs").toInteger()), pid, instance,
                        name.endsWith("100ns") ? "100ns" : name.endsWith("Operations") ? "operations" : "bytes", report);
                }
                if (!counters.isEmpty()) emitEvent({{"ph", "C"}, {"name", "process"}, {"pid", pid}, {"tid", 0}, {"ts", timestamp}, {"args", counters}});
                if (!raw.value("memoryAvailable").toBool() || !raw.value("cpuAvailable").toBool() || !raw.value("ioAvailable").toBool())
                    emitEvent({{"ph", "i"}, {"s", "p"}, {"name", "process_sample_unavailable"}, {"pid", pid}, {"tid", 0}, {"ts", timestamp},
                        {"args", QJsonObject{{"memoryError", raw.value("memoryError")}, {"cpuError", raw.value("cpuError")}, {"ioError", raw.value("ioError")}}}});
            } else if (kind == "process_group") {
                addValue(summaries, "process_group", "sampled_private_sum_not_unique_ram", raw.value("privateSumBytes"),
                    raw.value("timestampNs").toInteger(), pid, {}, "bytes", report);
                if (raw.value("available").toBool()) emitEvent({{"ph", "C"}, {"name", "sampled_private_sum_not_unique_ram"},
                    {"pid", pid}, {"tid", 0}, {"ts", timestamp}, {"args", QJsonObject{{"bytes", raw.value("privateSumBytes")}}}});
            } else if (kind == "footer") sawFooter = true;
        }
        if (!sawFooter) report.complete = false;
        write(csv, "category,name,process_id,process_instance,outcome,count,total_ns,min_ns,max_ns,total_bytes,first_value,last_value,min_value,max_value,delta_value,unit,availability,unavailable_count\n");
        for (const auto& s : summaries) {
            const bool scope = s.kind == "scope";
            const QString availability = !s.count ? "unavailable" : s.unavailable ? "partial" : "available";
            const auto row = csvRow({s.kind, s.name, number(s.pid), s.instance, s.outcome, number(s.count),
                scope ? number(s.totalNs) : QString{}, scope ? number(s.minNs) : QString{}, scope ? number(s.maxNs) : QString{},
                scope ? number(s.bytes) : QString{}, !scope && s.count ? number(s.first) : QString{},
                !scope && s.count ? number(s.last) : QString{}, !scope && s.count ? number(s.min) : QString{},
                !scope && s.count ? number(s.max) : QString{}, !scope && s.count ? number(s.last - s.first) : QString{},
                s.unit, availability, number(s.unavailable)});
            if (csv.pos() + row.size() + 1024 > csvBudget) { report.overflow = true; break; }
            write(csv, row);
        }
        if (!writeTimeline(QByteArray("],\"janus\":") + QJsonDocument(QJsonObject{{"schema", 1},
            {"overflow", report.overflow}, {"complete", report.complete},
            {"droppedEvents", QString::number(report.droppedEvents)}}).toJson(QJsonDocument::Compact) + '}', true))
            writeFailed = true;
        if (gzip && !gzip->flush()) writeFailed = true;
        write(csv, csvRow({"diagnostic", "overflow", {}, {}, {}, {}, {}, {}, {}, {}, {}, report.overflow ? "1" : "0"}));
        write(csv, csvRow({"diagnostic", "droppedEvents", {}, {}, {}, {}, {}, {}, {}, {}, {}, QString::number(report.droppedEvents)}));
        report.traceBytes = trace.pos();
        write(csv, csvRow({"diagnostic", "raw_bytes_included_in_process_io", {}, {}, {}, {}, {}, {}, {}, {}, {}, number(report.rawBytes)}));
        write(csv, csvRow({"diagnostic", "trace_export_bytes_after_sampling", {}, {}, {}, {}, {}, {}, {}, {}, {}, number(report.traceBytes)}));
        QByteArray finalRow;
        qint64 summaryBytes = csv.pos();
        for (int i = 0; i < 4; ++i) {
            finalRow = csvRow({"diagnostic", "summary_export_bytes_after_sampling", {}, {}, {}, {}, {}, {}, {}, {}, {}, number(summaryBytes)});
            summaryBytes = csv.pos() + finalRow.size();
        }
        write(csv, finalRow);
        report.summaryBytes = csv.pos();
        if (!trace.flush() || !csv.flush() || writeFailed) { report.error = QStringLiteral("trace_export_write_failed"); report.complete = false; }
    } catch (...) {
        report.complete = false;
        try { report.error = QStringLiteral("trace_export_failed"); } catch (...) {}
    }
}
} // namespace janus::base::perf_detail
