#include "WorkerProtocol.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <utility>

namespace janus::ai::detail {
namespace {
QString invalidData() { return qtTrId("模型处理返回了无效数据。"); }
QString protocolMismatch() { return qtTrId("模型处理协议不匹配。"); }
Result outcome(const QJsonObject& response, int exitCode) {
    if (exitCode == 0 && response.value(QStringLiteral("ok")).toBool()) return {};
    const QString code = response.value(QStringLiteral("error")).toString();
    Result result;
    if (code == QStringLiteral("memory_limit_exceeded") || code == QStringLiteral("allocation_failed"))
        result.error = qtTrId("模型处理时内存不足。");
    else
        result.error = qtTrId("模型处理失败：%1").arg(code.left(512));
    result.detail = response.value(QStringLiteral("detail")).toString().left(400);
    return result;
}
} // namespace

WorkerResponse::WorkerResponse(WorkerProtocol protocol, int expectedTiles, TileProgress progress)
    : m_protocol(protocol), m_expectedTiles(expectedTiles), m_progress(std::move(progress)) {}

QString WorkerResponse::append(const QByteArray& chunk) {
    if (!m_error.isEmpty()) return m_error;
    m_bytes += chunk.size();
    const qint64 maximum = (m_protocol == WorkerProtocol::Inpainting || m_protocol == WorkerProtocol::Ocr)
        ? 1024 : 65536;
    if (m_bytes > maximum) return m_error = invalidData();
    m_pending += chunk;
    if (m_protocol != WorkerProtocol::SuperResolution) return {};
    while (true) {
        const auto end = m_pending.indexOf('\n');
        if (end < 0) {
            if (m_pending.size() > 1024) return m_error = invalidData();
            return {};
        }
        if (end == 0 || end > 1024 || m_receivedResult) return m_error = invalidData();
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(m_pending.left(end), &error);
        m_pending.remove(0, end + 1);
        if (error.error != QJsonParseError::NoError || !document.isObject())
            return m_error = invalidData();
        const auto object = document.object();
        const auto protocol = object.value(QStringLiteral("protocol"));
        if (!protocol.isDouble() || protocol.toDouble() != 2) return m_error = invalidData();
        const auto type = object.value(QStringLiteral("type")).toString();
        if (type == QStringLiteral("progress")) {
            const auto done = object.value(QStringLiteral("completedTiles"));
            const auto total = object.value(QStringLiteral("totalTiles"));
            if (!done.isDouble() || !total.isDouble() || done.toDouble() != m_completed + 1
                || total.toDouble() != m_expectedTiles || done.toDouble() > m_expectedTiles)
                return m_error = invalidData();
            m_completed = done.toInt();
            if (m_progress) m_progress(m_completed, m_expectedTiles);
        } else if (type == QStringLiteral("result")) {
            if (!object.value(QStringLiteral("ok")).isBool()) return m_error = invalidData();
            if (object.value(QStringLiteral("ok")).toBool() && m_completed != m_expectedTiles)
                return m_error = invalidData();
            if (!object.value(QStringLiteral("ok")).toBool()
                && !object.value(QStringLiteral("error")).isString()) return m_error = invalidData();
            m_response = object;
            m_receivedResult = true;
        } else return m_error = invalidData();
    }
}

Result WorkerResponse::finish(int exitCode) const {
    if (!m_error.isEmpty()) return {m_error};
    if (m_protocol == WorkerProtocol::SuperResolution) {
        if (!m_pending.isEmpty()) return {invalidData()};
        if (!m_receivedResult) return {protocolMismatch()};
        return outcome(m_response, exitCode);
    }
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(m_pending, &parseError);
    const auto response = document.object();
    if (m_protocol == WorkerProtocol::Matting) {
        // Retain the original v1 compatibility rules. v2/v3/v4 are stricter.
        if (response.value(QStringLiteral("protocol")).toInt() != 1) return {protocolMismatch()};
    } else {
        const int expectedProto = m_protocol == WorkerProtocol::Ocr ? 4 : 3;
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) return {invalidData()};
        if (!response.value(QStringLiteral("protocol")).isDouble()
            || response.value(QStringLiteral("protocol")).toDouble() != expectedProto
            || response.value(QStringLiteral("type")).toString() != QStringLiteral("result")
            || !response.value(QStringLiteral("ok")).isBool()) return {protocolMismatch()};
    }
    return outcome(response, exitCode);
}

bool WorkerResponse::isResponseComplete() const noexcept {
    if (!m_error.isEmpty()) return true;
    if (m_protocol == WorkerProtocol::SuperResolution)
        return m_receivedResult && m_pending.isEmpty();
    return !m_pending.isEmpty() && m_pending.endsWith('\n');
}

} // namespace janus::ai::detail
