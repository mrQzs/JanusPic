#include "TableOcrClient.h"
#include "TableOcrDialog.h"

#include "janus/base/ConfigStore.h"

#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest/QtTest>

#include <atomic>

using namespace janus::ocr;

namespace {

QImage sampleTableImage() {
    QImage img(160, 90, QImage::Format_RGB32);
    img.fill(Qt::white);
    return img;
}

QByteArray readUtf8(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}

}  // namespace

class TableOcrTest final : public QObject {
    Q_OBJECT

private slots:
    // 1. Endpoint URL validation: strictly enforces HTTPS externally and allows loopback HTTP
    void endpointValidationEnforcesHttpsBoundary() {
        QUrl parsed;
        QString err;

        QVERIFY(!validateTableOcrEndpoint(QString(), &parsed, &err));
        QVERIFY(!err.isEmpty());

        QVERIFY(!validateTableOcrEndpoint(QStringLiteral("http://example.com/ocr"), &parsed, &err));
        QVERIFY(err.contains(QStringLiteral("HTTPS")));

        QVERIFY(!validateTableOcrEndpoint(QStringLiteral("ftp://example.com/ocr"), &parsed, &err));
        QVERIFY(!validateTableOcrEndpoint(QStringLiteral("https://user:secret@example.com/ocr"), &parsed, &err));

        QVERIFY2(validateTableOcrEndpoint(QStringLiteral("https://ocr.example.com/v1/table"), &parsed, &err),
                 qPrintable(err));
        QCOMPARE(parsed.scheme(), QStringLiteral("https"));

        QVERIFY2(validateTableOcrEndpoint(QStringLiteral("http://127.0.0.1:8088/table"), &parsed, &err),
                 qPrintable(err));
        QVERIFY2(validateTableOcrEndpoint(QStringLiteral("http://localhost:9000/table"), &parsed, &err),
                 qPrintable(err));
    }

    // 2. Serialization & atomic file export (RFC 4180 CSV quoting, TSV sanitization, Markdown pipe escaping)
    void serializesCsvTsvMarkdownAndExportsAtomically() {
        TableOcrData data;
        data.rows = {
            {QStringLiteral("名称"), QStringLiteral("说明"), QStringLiteral("金额")},
            {QStringLiteral("A, B"), QStringLiteral("含\"引号\"\n换行|竖线"), QStringLiteral("120.5")},
        };

        const QString csv = data.toCsv();
        QCOMPARE(csv, QStringLiteral("名称,说明,金额\r\n\"A, B\",\"含\"\"引号\"\"\n换行|竖线\",120.5"));

        const QString tsv = data.toTsv();
        QVERIFY(tsv.contains(QStringLiteral("名称\t说明\t金额\n")));
        QVERIFY(tsv.contains(QStringLiteral("A, B\t含\"引号\" 换行|竖线\t120.5")));

        const QString md = data.toMarkdown();
        QVERIFY(md.contains(QStringLiteral("| 名称 | 说明 | 金额 |")));
        QVERIFY(md.contains(QStringLiteral("| --- | --- | --- |")));
        QVERIFY(md.contains(QStringLiteral("含\"引号\"<br>换行\\|竖线")));

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QString err;
        const QString csvPath = tmp.filePath(QStringLiteral("out.csv"));
        QVERIFY2(exportTableToFile(csvPath, TableExportFormat::Csv, data, &err), qPrintable(err));
        QCOMPARE(QString::fromUtf8(readUtf8(csvPath)), csv);

        const QString mdPath = tmp.filePath(QStringLiteral("out.md"));
        QVERIFY2(exportTableToFile(mdPath, TableExportFormat::Markdown, data, &err), qPrintable(err));
        QCOMPARE(QString::fromUtf8(readUtf8(mdPath)), md);

        // Negative: empty table or unwritable target fails cleanly
        QVERIFY(!exportTableToFile(tmp.filePath(QStringLiteral("empty.csv")),
                                   TableExportFormat::Csv, TableOcrData{}, &err));
        QVERIFY(!exportTableToFile(tmp.path(), TableExportFormat::Csv, data, &err));
    }

    // 3. Response parser happy & negative cases
    void parsesTableJsonAndRejectsMalformedPayloads() {
        const auto r1 = parseTableOcrResponse(R"({"rows":[["Col1","Col2"],["V1",42]]})");
        QVERIFY2(r1.ok(), qPrintable(r1.error));
        QCOMPARE(r1.table.rowCount(), 2);
        QCOMPARE(r1.table.rows[1][1], QStringLiteral("42"));

        const auto r2 = parseTableOcrResponse(R"({"tables":[{"rows":[["H1"],["X"]]}]})");
        QVERIFY2(r2.ok(), qPrintable(r2.error));
        QCOMPARE(r2.table.rowCount(), 2);

        QVERIFY(!parseTableOcrResponse(QByteArray()).ok());
        QVERIFY(!parseTableOcrResponse("{bad").ok());
        QVERIFY(!parseTableOcrResponse(R"({"rows":[]})").ok());
        QVERIFY(!parseTableOcrResponse(R"({"rows":[[{"nested":true}]]})").ok());
        QVERIFY(!parseTableOcrResponse(R"({"error":"quota exceeded"})").ok());
    }

    // 4. UI E2E: Zero silent uploads (declining confirmation sends 0 requests), confirmed upload
    //            populates editable grid, edits reflect in Markdown/CSV, HTTP 500/timeout/cancel recover cleanly.
    void dialogEnforcesConfirmationHandlesEditAndNegativeNetworkModes() {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));

        enum class Mode { Ok, Http500, BadJson, Hang };
        std::atomic<int> mode{int(Mode::Ok)};
        std::atomic_int requestCount{0};
        QByteArray lastReceivedHeaders;

        connect(&server, &QTcpServer::newConnection, &server, [&] {
            while (QTcpSocket* sock = server.nextPendingConnection()) {
                connect(sock, &QTcpSocket::readyRead, sock, [sock, &mode, &requestCount, &lastReceivedHeaders] {
                    const QByteArray data = sock->readAll();
                    if (!sock->property("counted").toBool()) {
                        sock->setProperty("counted", true);
                        ++requestCount;
                        lastReceivedHeaders = data;
                    }
                    const auto m = static_cast<Mode>(mode.load());
                    if (m == Mode::Hang) return;   // intentionally do not reply (tests timeout & cancel)

                    QByteArray resp;
                    if (m == Mode::Ok) {
                        const QByteArray body = R"({"rows":[["项目","数量"],["苹果","10"]]})";
                        resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: "
                               + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                    } else if (m == Mode::Http500) {
                        const QByteArray body = R"({"error":"server failure"})";
                        resp = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: "
                               + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                    } else {
                        const QByteArray body = "not json at all";
                        resp = "HTTP/1.1 200 OK\r\nContent-Length: "
                               + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
                    }
                    sock->write(resp);
                    sock->flush();
                    sock->disconnectFromHost();
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });

        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("TableOcrTest"));
        cfg.remove(QStringLiteral("ocr/table/endpointUrl"));
        cfg.remove(QStringLiteral("ocr/table/apiToken"));

        bool allowConfirm = false;
        int confirmCalls = 0;
        TableOcrDialog::Options opts;
        opts.config = &cfg;
        opts.timeoutMs = 250;
        opts.confirmUpload = [&](const QString& host, const QSize& sz, qint64 bytes) {
            ++confirmCalls;
            Q_UNUSED(host);
            return allowConfirm && sz == QSize(160, 90) && bytes > 0;
        };

        TableOcrDialog dlg(sampleTableImage(), opts);
        auto* endpoint = dlg.findChild<QLineEdit*>(QStringLiteral("tableOcrEndpoint"));
        auto* token = dlg.findChild<QLineEdit*>(QStringLiteral("tableOcrToken"));
        auto* recognize = dlg.findChild<QPushButton*>(QStringLiteral("tableOcrRecognize"));
        auto* cancelBtn = dlg.findChild<QPushButton*>(QStringLiteral("tableOcrCancel"));
        auto* status = dlg.findChild<QLabel*>(QStringLiteral("tableOcrStatus"));
        auto* grid = dlg.findChild<QTableWidget*>(QStringLiteral("tableOcrGrid"));
        auto* copyMd = dlg.findChild<QPushButton*>(QStringLiteral("tableOcrCopyMd"));
        QVERIFY(endpoint && token && recognize && cancelBtn && status && grid && copyMd);

        // 1. Unconfigured endpoint -> rejected, 0 confirmations, 0 requests
        recognize->click();
        QCOMPARE(confirmCalls, 0);
        QCOMPARE(requestCount.load(), 0);

        // 2. External non-HTTPS URL -> rejected, 0 confirmations, 0 requests
        endpoint->setText(QStringLiteral("http://example.com/table"));
        recognize->click();
        QCOMPARE(confirmCalls, 0);
        QCOMPARE(requestCount.load(), 0);

        // 3. Valid loopback URL, user DECLINES confirmation -> 0 network requests sent!
        const QString localUrl = QStringLiteral("http://127.0.0.1:%1/table").arg(server.serverPort());
        endpoint->setText(localUrl);
        token->setText(QStringLiteral("test-secret-token"));
        allowConfirm = false;
        recognize->click();
        QCOMPARE(confirmCalls, 1);
        QTest::qWait(80);
        QCOMPARE(requestCount.load(), 0);
        QVERIFY(status->text().contains(QStringLiteral("未发送")));

        // 4. User CONFIRMS -> sends POST with Bearer token, fills editable grid, edit reflects in Markdown!
        allowConfirm = true;
        recognize->click();
        QTRY_COMPARE_WITH_TIMEOUT(grid->rowCount(), 2, 3000);
        QCOMPARE(requestCount.load(), 1);
        QVERIFY(lastReceivedHeaders.contains("Authorization: Bearer test-secret-token"));
        QCOMPARE(grid->item(1, 0)->text(), QStringLiteral("苹果"));
        grid->item(1, 1)->setText(QStringLiteral("99"));   // User edits recognized cell
        copyMd->click();
        QVERIFY(QGuiApplication::clipboard()->text().contains(QStringLiteral("| 苹果 | 99 |")));

        // 5. HTTP 500 -> explicit error message, controls recover
        mode.store(int(Mode::Http500));
        recognize->click();
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("HTTP 500")), 3000);
        QVERIFY(recognize->isEnabled());

        // 6. Malformed JSON -> explicit error
        mode.store(int(Mode::BadJson));
        recognize->click();
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("JSON")), 3000);

        // 7. Server hang -> timeout cleanly aborts request and restores UI
        mode.store(int(Mode::Hang));
        recognize->click();
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("超时")), 3000);
        QVERIFY(recognize->isEnabled());

        // 8. Mid-flight user cancel aborts hanging request immediately
        recognize->click();
        QTRY_VERIFY_WITH_TIMEOUT(cancelBtn->isVisibleTo(&dlg), 1000);
        cancelBtn->click();
        QTRY_VERIFY_WITH_TIMEOUT(status->text().contains(QStringLiteral("取消")), 2000);
        QVERIFY(recognize->isEnabled());
    }
};

QTEST_MAIN(TableOcrTest)
#include "TableOcrTest.moc"
