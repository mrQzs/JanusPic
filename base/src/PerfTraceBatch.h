#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>
#include <utility>

namespace janus::base::perf_detail {
inline constexpr qsizetype TraceBatchLimit = 64 * 1024;
inline constexpr qsizetype TraceLineLimit = 96 * 1024;
inline constexpr qsizetype TraceRecordLimit = 16 * 1024;

inline QByteArray encodeTraceBatch(const QByteArray& payload) {
    if (payload.isEmpty() || payload.size() > TraceBatchLimit || !payload.endsWith('\n')) return {};
    const auto compressed = qCompress(payload, 1);
    if (compressed.isEmpty()) return {};
    return QJsonDocument(QJsonObject{{"kind", "batch"}, {"codec", "qcompress-zlib"},
        {"data", QString::fromLatin1(compressed.toBase64())}}).toJson(QJsonDocument::Compact) + '\n';
}

// Private reader for files produced by this process, not an untrusted trace
// import API. qUncompress treats its prefix as a size hint rather than a hard
// inflate limit; only internally generated batches are accepted by this flow.
inline bool decodeTraceBatch(const QJsonObject& object, QByteArray& payload) {
    if (object.value("kind") != "batch" || object.value("codec") != "qcompress-zlib"
        || !object.value("data").isString()) return false;
    const auto encoded = object.value("data").toString();
    if (encoded.size() > TraceLineLimit) return false;
    const auto base64 = QByteArray::fromBase64Encoding(encoded.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!base64 || base64.decoded.size() < 6 || base64.decoded.size() > TraceBatchLimit + 1024) return false;
    const auto expected = qFromBigEndian<quint32>(base64.decoded.constData());
    if (!expected || expected > TraceBatchLimit) return false;
    auto decoded = qUncompress(base64.decoded);
    if (decoded.size() != expected || !decoded.endsWith('\n')) return false;
    payload = std::move(decoded);
    return true;
}
} // namespace janus::base::perf_detail
