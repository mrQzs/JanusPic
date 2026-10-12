#pragma once

// Private diagnostics for the existing PNG file protocol. This measures the
// time spent inside QFile/QSaveFile's logical device operations, NOT physical
// disk latency. Qt/OS buffering still applies. Total PNG spans also include
// codec work, allocation, validation and conversion, so their difference from
// device time is not a pure codec-CPU measurement. No encoded-image copy is made.
// QImageWriter also calls non-virtual QFileDevice::flush() internally; that
// final flush stays in the total PNG span and cannot be intercepted by this
// subclass. Flushes performed inside writeData ARE included in write_ns.
#include "janus/base/PerfTrace.h"

#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QImageWriter>
#include <QSaveFile>

namespace janus::ai::detail {

struct ImageIoStats {
    qint64 readBytes = 0, writeBytes = 0;
    qint64 readNs = 0, writeNs = 0, finalizeNs = 0;
    qint64 readCalls = 0, writeCalls = 0, errors = 0;
};

class ImageIoProbe final {
public:
    ImageIoProbe() noexcept {
        const auto session = base::perfSessionId();
        if (!session) return;
        m_context = base::perfNewContext();
        if (!m_context.operationId || base::perfSessionId() != session) return;
        m_session = session;
        // The zero-valued marker is session-bound too: even a capture switch
        // immediately after the check above cannot place this start in B.
        base::perfCounterForSession("ai.png.logical_io", 0, m_context, m_session);
    }
    ~ImageIoProbe() noexcept {
        if (!m_session) return;
        base::perfCounterForSession("ai.png.logical_io.read_bytes", m_stats.readBytes, m_context, m_session);
        base::perfCounterForSession("ai.png.logical_io.read_ns", m_stats.readNs, m_context, m_session);
        base::perfCounterForSession("ai.png.logical_io.read_calls", m_stats.readCalls, m_context, m_session);
        base::perfCounterForSession("ai.png.logical_io.write_bytes", m_stats.writeBytes, m_context, m_session);
        base::perfCounterForSession("ai.png.logical_io.write_ns", m_stats.writeNs, m_context, m_session);
        base::perfCounterForSession("ai.png.logical_io.write_calls", m_stats.writeCalls, m_context, m_session);
        base::perfCounterForSession("ai.png.logical_io.finalize_ns", m_stats.finalizeNs, m_context, m_session);
        base::perfCounterForSession("ai.png.logical_io.errors", m_stats.errors, m_context, m_session);
    }
    bool enabled() const noexcept { return m_session != 0; }
    const ImageIoStats& stats() const noexcept { return m_stats; }
    void read(qint64 bytes, qint64 ns) noexcept {
        ++m_stats.readCalls; m_stats.readNs += ns;
        if (bytes < 0) ++m_stats.errors; else m_stats.readBytes += bytes;
    }
    void write(qint64 bytes, qint64 ns) noexcept {
        ++m_stats.writeCalls; m_stats.writeNs += ns;
        if (bytes < 0) ++m_stats.errors; else m_stats.writeBytes += bytes;
    }
    void finalize(bool ok, qint64 ns) noexcept {
        m_stats.finalizeNs += ns;
        if (!ok) ++m_stats.errors;
    }
private:
    quint64 m_session = 0;
    base::PerfContext m_context;
    ImageIoStats m_stats;
};

class PerfImageFile final : public QFile {
public:
    explicit PerfImageFile(const QString& path) : QFile(path) {}
    const ImageIoStats& ioStats() const noexcept { return m_probe.stats(); }
    // Account for close after the writer, including close's normal flush.
    // Do not add a flush/retry that the filename-based writer does not perform.
    // Reads need no extra flush; normal QFile destruction closes them.
    bool finishWrite() {
        if (!m_probe.enabled()) { close(); return error() == QFileDevice::NoError; }
        QElapsedTimer timer; timer.start();
        close();
        const bool ok = error() == QFileDevice::NoError;
        m_probe.finalize(ok, timer.nsecsElapsed());
        return ok;
    }
protected:
    qint64 readData(char* data, qint64 size) override {
        if (!m_probe.enabled()) return QFile::readData(data, size);
        QElapsedTimer timer; timer.start();
        const qint64 count = QFile::readData(data, size);
        m_probe.read(count, timer.nsecsElapsed());
        return count;
    }
    qint64 writeData(const char* data, qint64 size) override {
        if (!m_probe.enabled()) return QFile::writeData(data, size);
        QElapsedTimer timer; timer.start();
        const qint64 count = QFile::writeData(data, size);
        m_probe.write(count, timer.nsecsElapsed());
        return count;
    }
private:
    ImageIoProbe m_probe;
};

// QSaveFile must keep its temporary-file/atomic-commit semantics in the worker.
// It derives from QFileDevice, so it cannot use the QFile subclass above.
class PerfImageSaveFile final : public QSaveFile {
public:
    explicit PerfImageSaveFile(const QString& path) : QSaveFile(path) {}
    const ImageIoStats& ioStats() const noexcept { return m_probe.stats(); }
    bool commit() {
        if (!m_probe.enabled()) return QSaveFile::commit();
        QElapsedTimer timer; timer.start();
        const bool ok = QSaveFile::commit();
        m_probe.finalize(ok, timer.nsecsElapsed());
        return ok;
    }
protected:
    qint64 writeData(const char* data, qint64 size) override {
        if (!m_probe.enabled()) return QSaveFile::writeData(data, size);
        QElapsedTimer timer; timer.start();
        const qint64 count = QSaveFile::writeData(data, size);
        m_probe.write(count, timer.nsecsElapsed());
        return count;
    }
private:
    ImageIoProbe m_probe;
};

inline void configureIpcPngWriter(QImageWriter& writer, const QImage& image) {
    // Only the RGB/RGBA formats with measured round-trip improvement use the
    // fast lossless mode. Qt maps compression 11/100 to zlib level 1. Masks and
    // grayscale mattes keep their existing settings; the file protocol, sample
    // depth, ICC and alpha are unchanged. This is not an export-quality option.
    switch (image.format()) {
    case QImage::Format_RGB888:
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:
    case QImage::Format_RGBA64:
        writer.setCompression(11);
        break;
    default:
        break;
    }
}

inline bool saveInputPng(const QImage& image, const QString& path) {
    if (image.isNull()) return false; // QImage::save(filename) does not open an empty image's path.
    if (!base::perfEnabled()) {
        QImageWriter writer(path, "PNG");
        configureIpcPngWriter(writer, image);
        return writer.write(image);
    }
    PerfImageFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return false;
    QImageWriter writer(&file, "PNG");
    configureIpcPngWriter(writer, image);
    const bool encoded = writer.write(image);
    file.finishWrite();
    // QImage::save(filename) returns the writer result and ignores close/flush
    // errors. Diagnostics record them without changing that existing contract.
    return encoded;
}

} // namespace janus::ai::detail
