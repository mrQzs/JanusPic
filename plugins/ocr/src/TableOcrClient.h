#pragma once

#include <QByteArray>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace janus::ocr {

enum class TableExportFormat { Csv, Tsv, Markdown };

struct TableOcrData {
    QVector<QStringList> rows;

    bool isEmpty() const noexcept { return rows.isEmpty() || columnCount() == 0; }
    int  rowCount() const noexcept { return rows.size(); }
    int  columnCount() const noexcept;

    QString toCsv() const;
    QString toTsv() const;
    QString toMarkdown() const;
};

struct TableOcrResult {
    TableOcrData table;
    QString      error;
    bool         cancelled = false;
    int          httpStatus = 0;

    bool ok() const noexcept { return error.isEmpty() && !cancelled; }
};

// Strictly validates user-configured table OCR endpoint URLs.
// External hosts MUST use https://; http:// is permitted only for loopback (localhost/127.0.0.1/::1).
bool validateTableOcrEndpoint(const QString& rawUrl,
                              QUrl* parsedOut = nullptr,
                              QString* errorOut = nullptr);

// Rejects control characters (CR/LF/NUL) in optional Bearer tokens to prevent HTTP header injection.
bool validateTableOcrToken(const QString& rawToken,
                           QString* errorOut = nullptr);

// Strictly validates and parses JSON table payloads:
// {"rows": [["A","B"], ...]} or {"tables": [{"rows": [["A","B"], ...]}]}.
TableOcrResult parseTableOcrResponse(const QByteArray& jsonBytes);

// Atomically writes serialized table data to disk via QSaveFile.
bool exportTableToFile(const QString& path,
                       TableExportFormat format,
                       const TableOcrData& table,
                       QString* errorOut = nullptr);

// Cancelable, timeout-guarded HTTP JSON client for opt-in online table OCR.
class TableOcrRequest final : public QObject {
    Q_OBJECT
public:
    explicit TableOcrRequest(QObject* parent = nullptr);
    ~TableOcrRequest() override;

    bool isRunning() const noexcept { return m_reply != nullptr; }

    void start(const QUrl& endpoint,
               const QString& apiToken,
               const QByteArray& pngBytes,
               const QSize& imageSize,
               int timeoutMs = 30000);
    void cancel();

signals:
    void finished(const janus::ocr::TableOcrResult& result);

private:
    void finishWith(const TableOcrResult& result);

    QNetworkAccessManager* m_nam = nullptr;
    QNetworkReply*         m_reply = nullptr;
    QTimer*                m_timer = nullptr;
    QByteArray             m_buffer;
    bool                   m_cancelled = false;
    bool                   m_timedOut = false;
    bool                   m_tooLarge = false;
};

}  // namespace janus::ocr
