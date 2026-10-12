#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QIODevice>
#include <QtEndian>
#include <array>
#include <utility>

namespace janus::base::perf_detail {
inline constexpr qsizetype TraceGzipChunkLimit = 64 * 1024;

inline quint32 traceCrc32(QByteArrayView bytes) noexcept {
    static constexpr auto table = [] {
        std::array<quint32, 256> values{};
        for (quint32 index = 0; index < values.size(); ++index) {
            quint32 value = index;
            for (int bit = 0; bit < 8; ++bit)
                value = (value >> 1) ^ ((value & 1) ? 0xedb88320U : 0U);
            values[index] = value;
        }
        return values;
    }();
    quint32 value = 0xffffffffU;
    for (const char byte : bytes)
        value = table[(value ^ quint8(byte)) & 0xffU] ^ (value >> 8);
    return value ^ 0xffffffffU;
}

// qCompress supplies the same DEFLATE payload as gzip. Replace its Qt length
// prefix and zlib wrapper with a deterministic gzip header and CRC32/ISIZE.
// One member has at most 64KiB of input; no additional compression dependency.
inline QByteArray encodeTraceGzipMember(QByteArrayView bytes) {
    if (bytes.isEmpty() || bytes.size() > TraceGzipChunkLimit) return {};
    const auto compressed = qCompress(reinterpret_cast<const uchar*>(bytes.data()), bytes.size(), 1);
    if (compressed.size() < 10) return {};
    QByteArray member("\x1f\x8b\x08\x00\x00\x00\x00\x00\x04\xff", 10);
    member.append(compressed.constData() + 6, compressed.size() - 10);
    char trailer[8];
    qToLittleEndian<quint32>(traceCrc32(bytes), trailer);
    qToLittleEndian<quint32>(quint32(bytes.size()), trailer + 4);
    member.append(trailer, sizeof(trailer));
    return member;
}

// Export-only bounded buffering. Each append is one complete JSON fragment;
// reject a fragment before accepting any of its bytes if the file budget is
// exhausted. A reserved tail lets the caller still close the JSON document.
// Concatenated gzip members decode to the original uninterrupted JSON stream.
class TraceGzipWriter final {
public:
    TraceGzipWriter(QIODevice& output, qint64 budget) : m_output(output), m_budget(budget) {
        m_buffer.reserve(TraceGzipChunkLimit);
    }
    bool append(QByteArrayView bytes, qsizetype reservedTailBytes = 512) {
        if (m_failed || bytes.size() > TraceGzipChunkLimit || reservedTailBytes < 0
            || reservedTailBytes > TraceGzipChunkLimit) {
            m_failed = true;
            return false;
        }
        if (bytes.isEmpty()) return true;
        if (m_buffer.size() + bytes.size() > TraceGzipChunkLimit && !flush()) return false;
        const qint64 reserve = reservedTailBytes ? bound(reservedTailBytes) : 0;
        if (m_output.pos() + bound(m_buffer.size() + bytes.size()) + reserve > m_budget) {
            // Flush an already accepted fragment batch first: compression can
            // make room without dropping any accepted event or growing memory.
            if (!flush()) return false;
            if (m_output.pos() + bound(bytes.size()) + reserve > m_budget) {
                m_overflow = true;
                return false;
            }
        }
        m_buffer.append(bytes.data(), bytes.size());
        return true;
    }
    bool flush() {
        if (m_failed) return false;
        if (m_buffer.isEmpty()) return true;
        const auto member = encodeTraceGzipMember(m_buffer);
        if (member.isEmpty()) { m_failed = true; return false; }
        if (m_output.pos() + member.size() > m_budget) { m_overflow = true; return false; }
        if (m_output.write(member) != member.size()) { m_failed = true; return false; }
        m_buffer.clear();
        return true;
    }
    bool overflowed() const noexcept { return m_overflow; }
    bool failed() const noexcept { return m_failed; }
private:
    // zlib's conservative compressBound, plus the gzip wrapper replacement.
    static qint64 bound(qsizetype size) noexcept {
        return qint64(size) + (size >> 12) + (size >> 14) + (size >> 25) + 32;
    }
    QIODevice& m_output;
    const qint64 m_budget;
    QByteArray m_buffer;
    bool m_overflow = false, m_failed = false;
};
} // namespace janus::base::perf_detail
