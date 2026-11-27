#include "TableOcrClient.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace janus::ocr {

namespace {

constexpr qint64 kMaxResponseBytes = 8LL * 1024 * 1024;
constexpr int kMaxRows = 5000;
constexpr int kMaxCols = 200;

void setErr(QString* out, const QString& msg) {
    if (out) *out = msg;
}

// Neutralize spreadsheet formula/DDE injection on cells starting with =, +, -, @, TAB, or CR
// while preserving plain finite numbers (e.g. -12.34).
QString neutralizeFormulaCell(const QString& cell) {
    if (cell.isEmpty()) return cell;
    const QChar first = cell.at(0);
    if (first == QLatin1Char('=') || first == QLatin1Char('+') || first == QLatin1Char('-')
        || first == QLatin1Char('@') || first == QLatin1Char('\t') || first == QLatin1Char('\r')) {
        if (first == QLatin1Char('+') || first == QLatin1Char('-')) {
            bool numOk = false;
            const double val = cell.trimmed().toDouble(&numOk);
            if (numOk && std::isfinite(val)) return cell;
        }
        return QLatin1Char('\'') + cell;
    }
    return cell;
}

QString csvEscapeCell(const QString& rawCell) {
    const QString cell = neutralizeFormulaCell(rawCell);
    bool needsQuotes = false;
    for (QChar ch : cell) {
        if (ch == QLatin1Char(',') || ch == QLatin1Char('"')
            || ch == QLatin1Char('\n') || ch == QLatin1Char('\r')) {
            needsQuotes = true;
            break;
        }
    }
    if (!needsQuotes) return cell;
    QString escaped = cell;
    escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

QString tsvEscapeCell(QString cell) {
    cell.replace(QStringLiteral("\r\n"), QStringLiteral(" "));
    cell.replace(QLatin1Char('\r'), QLatin1Char(' '));
    cell.replace(QLatin1Char('\n'), QLatin1Char(' '));
    cell.replace(QLatin1Char('\t'), QLatin1Char(' '));
    return neutralizeFormulaCell(cell);
}

QString markdownEscapeCell(QString cell) {
    cell.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    cell.replace(QLatin1Char('|'), QStringLiteral("\\|"));
    cell.replace(QStringLiteral("\r\n"), QStringLiteral("<br>"));
    cell.replace(QLatin1Char('\r'), QStringLiteral("<br>"));
    cell.replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    return cell;
}

bool parseRowArray(const QJsonArray& arr, QVector<QStringList>& outRows, QString& errOut) {
    if (arr.isEmpty()) {
        errOut = qtTrId("服务未返回任何表格行。");
        return false;
    }
    if (arr.size() > kMaxRows) {
        errOut = qtTrId("返回的表格行数超出上限（5000 行）。");
        return false;
    }
    outRows.reserve(arr.size());
    int maxCols = 0;
    for (const QJsonValue& rowVal : arr) {
        if (!rowVal.isArray()) {
            errOut = qtTrId("表格响应中的行数据格式无效。");
            return false;
        }
        const QJsonArray cells = rowVal.toArray();
        if (cells.size() > kMaxCols) {
            errOut = qtTrId("返回的表格列数超出上限（200 列）。");
            return false;
        }
        maxCols = std::max(maxCols, int(cells.size()));
        QStringList row;
        row.reserve(cells.size());
        for (const QJsonValue& cellVal : cells) {
            if (cellVal.isString()) {
                row.push_back(cellVal.toString());
            } else if (cellVal.isDouble()) {
                const double v = cellVal.toDouble();
                if (std::isfinite(v) && std::trunc(v) == v && std::abs(v) <= 9007199254740991.0)
                    row.push_back(QString::number(qint64(v)));
                else
                    row.push_back(QString::number(v, 'g', 15));
            } else if (cellVal.isBool()) {
                row.push_back(cellVal.toBool() ? QStringLiteral("true") : QStringLiteral("false"));
            } else if (cellVal.isNull() || cellVal.isUndefined()) {
                row.push_back(QString());
            } else {
                errOut = qtTrId("表格响应中包含不支持的单元格数据类型。");
                return false;
            }
        }
        outRows.push_back(std::move(row));
    }
    if (maxCols <= 0) {
        errOut = qtTrId("服务未返回任何有效表格列。");
        return false;
    }
    return true;
}

}  // namespace

int TableOcrData::columnCount() const noexcept {
    int maxCols = 0;
    for (const QStringList& r : rows) maxCols = std::max(maxCols, int(r.size()));
    return maxCols;
}

QString TableOcrData::toCsv() const {
    const int cols = columnCount();
    QStringList lines;
    lines.reserve(rows.size());
    for (const QStringList& row : rows) {
        QStringList encoded;
        encoded.reserve(cols);
        for (int c = 0; c < cols; ++c)
            encoded.push_back(csvEscapeCell(c < row.size() ? row.at(c) : QString()));
        lines.push_back(encoded.join(QLatin1Char(',')));
    }
    return lines.join(QStringLiteral("\r\n"));
}

QString TableOcrData::toTsv() const {
    const int cols = columnCount();
    QStringList lines;
    lines.reserve(rows.size());
    for (const QStringList& row : rows) {
        QStringList encoded;
        encoded.reserve(cols);
        for (int c = 0; c < cols; ++c)
            encoded.push_back(tsvEscapeCell(c < row.size() ? row.at(c) : QString()));
        lines.push_back(encoded.join(QLatin1Char('\t')));
    }
    return lines.join(QLatin1Char('\n'));
}

QString TableOcrData::toMarkdown() const {
    if (rows.isEmpty()) return {};
    const int cols = columnCount();
    if (cols <= 0) return {};

    auto formatRow = [cols](const QStringList& row) {
        QStringList cells;
        cells.reserve(cols);
        for (int c = 0; c < cols; ++c)
            cells.push_back(markdownEscapeCell(c < row.size() ? row.at(c) : QString()));
        return QStringLiteral("| ") + cells.join(QStringLiteral(" | ")) + QStringLiteral(" |");
    };

    QStringList lines;
    lines.reserve(rows.size() + 1);
    lines.push_back(formatRow(rows.first()));
    QStringList sep;
    sep.reserve(cols);
    for (int c = 0; c < cols; ++c) sep.push_back(QStringLiteral("---"));
    lines.push_back(QStringLiteral("| ") + sep.join(QStringLiteral(" | ")) + QStringLiteral(" |"));
    for (int r = 1; r < rows.size(); ++r) lines.push_back(formatRow(rows.at(r)));
    return lines.join(QLatin1Char('\n'));
}

bool validateTableOcrEndpoint(const QString& rawUrl, QUrl* parsedOut, QString* errorOut) {
    const QString trimmed = rawUrl.trimmed();
    if (trimmed.isEmpty()) {
        setErr(errorOut, qtTrId("请先配置表格识别服务的 HTTPS 地址。"));
        return false;
    }
    const QUrl url = QUrl::fromUserInput(trimmed);
    if (!url.isValid() || url.host().isEmpty()) {
        setErr(errorOut, qtTrId("表格识别服务地址格式无效。"));
        return false;
    }
    if (!url.userInfo().isEmpty()) {
        setErr(errorOut, qtTrId("服务地址不得包含明文账号或密码，请使用令牌栏配置。"));
        return false;
    }
    const QString scheme = url.scheme().toLower();
    const QString host = url.host().toLower();
    const bool loopback = (host == QLatin1String("127.0.0.1")
                           || host == QLatin1String("localhost")
                           || host == QLatin1String("::1"));
    if (scheme == QLatin1String("https")) {
        if (parsedOut) *parsedOut = url;
        return true;
    }
    if (scheme == QLatin1String("http") && loopback) {
        if (parsedOut) *parsedOut = url;
        return true;
    }
    if (scheme == QLatin1String("http")) {
        setErr(errorOut, qtTrId("出于隐私安全限制，外部表格识别服务仅允许使用 HTTPS 协议。"));
        return false;
    }
    setErr(errorOut, qtTrId("不支持的协议类型，请使用 HTTPS 地址。"));
    return false;
}

bool validateTableOcrToken(const QString& rawToken, QString* errorOut) {
    const QString trimmed = rawToken.trimmed();
    for (QChar ch : trimmed) {
        const ushort u = ch.unicode();
        if (u < 0x20 || u == 0x7F) {
            setErr(errorOut, qtTrId("访问令牌包含非法换行或控制字符。"));
            return false;
        }
    }
    return true;
}

TableOcrResult parseTableOcrResponse(const QByteArray& jsonBytes) {
    TableOcrResult out;
    if (jsonBytes.isEmpty() || jsonBytes.size() > kMaxResponseBytes) {
        out.error = qtTrId("表格识别服务返回内容为空或超出大小限制。");
        return out;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        out.error = qtTrId("表格识别服务返回了无效的 JSON 数据。");
        return out;
    }
    const QJsonObject obj = doc.object();
    if (obj.contains(QStringLiteral("error")) && obj.value(QStringLiteral("error")).isString()
        && !obj.value(QStringLiteral("error")).toString().trimmed().isEmpty()) {
        out.error = qtTrId("表格识别服务返回错误：%1")
                        .arg(obj.value(QStringLiteral("error")).toString().left(240));
        return out;
    }

    QJsonArray rowArray;
    if (obj.value(QStringLiteral("rows")).isArray()) {
        rowArray = obj.value(QStringLiteral("rows")).toArray();
    } else if (obj.value(QStringLiteral("tables")).isArray()) {
        const QJsonArray tables = obj.value(QStringLiteral("tables")).toArray();
        if (tables.isEmpty() || !tables.first().isObject()
            || !tables.first().toObject().value(QStringLiteral("rows")).isArray()) {
            out.error = qtTrId("表格识别响应中未找到有效表格数据。");
            return out;
        }
        rowArray = tables.first().toObject().value(QStringLiteral("rows")).toArray();
    } else {
        out.error = qtTrId("表格识别响应缺少 rows 或 tables 字段。");
        return out;
    }

    QString parseErr;
    if (!parseRowArray(rowArray, out.table.rows, parseErr)) {
        out.error = parseErr;
        out.table.rows.clear();
        return out;
    }
    return out;
}

bool exportTableToFile(const QString& path,
                       TableExportFormat format,
                       const TableOcrData& table,
                       QString* errorOut) {
    if (path.trimmed().isEmpty()) {
        setErr(errorOut, qtTrId("导出路径为空。"));
        return false;
    }
    if (table.isEmpty()) {
        setErr(errorOut, qtTrId("没有可导出的表格数据。"));
        return false;
    }
    QString text;
    switch (format) {
    case TableExportFormat::Csv:      text = table.toCsv(); break;
    case TableExportFormat::Tsv:      text = table.toTsv(); break;
    case TableExportFormat::Markdown: text = table.toMarkdown(); break;
    }
    const QByteArray bytes = text.toUtf8();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        file.cancelWriting();
        setErr(errorOut, qtTrId("无法保存表格文件：%1").arg(file.errorString()));
        return false;
    }
    return true;
}

TableOcrRequest::TableOcrRequest(QObject* parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)),
      m_timer(new QTimer(this)) {
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, [this] {
        if (!m_reply) return;
        m_timedOut = true;
        m_reply->abort();
    });
}

TableOcrRequest::~TableOcrRequest() {
    if (m_timer) m_timer->stop();
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
}

void TableOcrRequest::start(const QUrl& endpoint,
                            const QString& apiToken,
                            const QByteArray& pngBytes,
                            const QSize& imageSize,
                            int timeoutMs) {
    if (m_reply) return;
    m_cancelled = false;
    m_timedOut = false;
    m_tooLarge = false;
    m_buffer.clear();

    QString tokenErr;
    if (!validateTableOcrToken(apiToken, &tokenErr)) {
        TableOcrResult res;
        res.error = tokenErr;
        QTimer::singleShot(0, this, [this, res] { finishWith(res); });
        return;
    }

    const QJsonObject payload{
        {QStringLiteral("imageBase64"), QString::fromLatin1(pngBytes.toBase64())},
        {QStringLiteral("format"), QStringLiteral("png")},
        {QStringLiteral("width"), imageSize.width()},
        {QStringLiteral("height"), imageSize.height()},
    };
    const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);

    QNetworkRequest req(endpoint);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    // Never auto-follow redirects on authenticated image uploads: forwarding the PNG
    // and Bearer token to another host would violate the user's explicit host consent.
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::ManualRedirectPolicy);
    if (!apiToken.trimmed().isEmpty()) {
        req.setRawHeader("Authorization",
                         QByteArray("Bearer ") + apiToken.trimmed().toUtf8());
    }

    m_reply = m_nam->post(req, body);
    m_reply->setReadBufferSize(256 * 1024);
    m_timer->start(std::clamp(timeoutMs, 50, 120000));

    auto drainReply = [this](QNetworkReply* reply) {
        if (!reply || m_tooLarge) return;
        while (reply->bytesAvailable() > 0) {
            const qint64 remaining = (kMaxResponseBytes + 1) - m_buffer.size();
            if (remaining <= 0) {
                m_tooLarge = true;
                reply->abort();
                return;
            }
            const QByteArray chunk = reply->read(std::min<qint64>(remaining, 256 * 1024));
            m_buffer.append(chunk);
            if (m_buffer.size() > kMaxResponseBytes) {
                m_tooLarge = true;
                reply->abort();
                return;
            }
        }
    };

    connect(m_reply, &QIODevice::readyRead, this, [this, drainReply] {
        drainReply(m_reply);
    });

    connect(m_reply, &QNetworkReply::finished, this, [this, drainReply] {
        m_timer->stop();
        QNetworkReply* reply = m_reply;
        m_reply = nullptr;
        if (!reply) return;

        drainReply(reply);
        const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QUrl redirectTarget = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        const QNetworkReply::NetworkError netErr = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bodyBytes = std::move(m_buffer);
        m_buffer.clear();
        reply->deleteLater();

        if (m_cancelled) {
            TableOcrResult res;
            res.cancelled = true;
            finishWith(res);
            return;
        }
        if (m_tooLarge || bodyBytes.size() > kMaxResponseBytes) {
            TableOcrResult res;
            res.httpStatus = httpStatus;
            res.error = qtTrId("表格识别服务响应超出大小限制（8 MB）。");
            finishWith(res);
            return;
        }
        if (m_timedOut) {
            TableOcrResult res;
            res.error = qtTrId("联网表格识别请求超时，请检查服务状态或稍后重试。");
            finishWith(res);
            return;
        }
        if ((httpStatus >= 300 && httpStatus < 400) || !redirectTarget.isEmpty()) {
            TableOcrResult res;
            res.httpStatus = httpStatus;
            res.error = qtTrId("表格识别服务返回了重定向（HTTP %1），出于隐私保护已拒绝自动转发。").arg(httpStatus);
            finishWith(res);
            return;
        }
        if (netErr != QNetworkReply::NoError || (httpStatus > 0 && (httpStatus < 200 || httpStatus >= 300))) {
            TableOcrResult res;
            res.httpStatus = httpStatus;
            res.error = httpStatus > 0
                ? qtTrId("表格识别服务返回 HTTP %1：%2").arg(httpStatus).arg(errStr)
                : qtTrId("表格识别网络请求失败：%1").arg(errStr);
            finishWith(res);
            return;
        }

        TableOcrResult parsed = parseTableOcrResponse(bodyBytes);
        parsed.httpStatus = httpStatus;
        finishWith(parsed);
    });
}

void TableOcrRequest::cancel() {
    if (!m_reply) return;
    m_cancelled = true;
    m_timer->stop();
    m_reply->abort();
}

void TableOcrRequest::finishWith(const TableOcrResult& result) {
    emit finished(result);
}

}  // namespace janus::ocr
