#include "janus/ai/OcrModel.h"
#include "OcrDialog.h"
#include "OcrSelectDialog.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtConcurrent>
#include <QtTest/QtTest>

#include <atomic>
#include <memory>

using namespace janus::ai;
using namespace janus::ocr;

namespace {

void writeBytes(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY2(f.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
    QCOMPARE(f.write(bytes), qint64(bytes.size()));
    f.close();
}

void writeSized(const QString& path, qint64 size, char fill = 0) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY2(f.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
    if (size > 0) {
        if (fill == 0) {
            QVERIFY(f.resize(size));
        } else {
            QByteArray chunk(65536, fill);
            qint64 rem = size;
            while (rem > 0) {
                const qint64 n = qMin<qint64>(rem, chunk.size());
                QCOMPARE(f.write(chunk.constData(), n), n);
                rem -= n;
            }
        }
    }
    f.close();
}

}  // namespace

class OcrOnnxBackendTest : public QObject {
    Q_OBJECT

private slots:
    // 1. Embedded model catalog integrity: pinned URLs, Apache-2.0 license, valid 64-hex SHA-256
    void catalogHasPinnedSourcesLicensesAndChecksums() {
        const auto pkgs = ocrModelPackages();
        QVERIFY(pkgs.size() >= 2);
        for (const auto& pkg : pkgs) {
            QVERIFY(!pkg.languageTag.isEmpty());
            QVERIFY(!pkg.displayName.isEmpty());
            QVERIFY(!pkg.modelName.isEmpty());
            QCOMPARE(pkg.license, QStringLiteral("Apache-2.0"));
            QVERIFY(pkg.sourceUrl.startsWith(QStringLiteral("https://")));
            QVERIFY(pkg.detAsset.url.startsWith(QStringLiteral("https://")));
            QVERIFY(pkg.recAsset.url.startsWith(QStringLiteral("https://")));
            QCOMPARE(pkg.detAsset.sha256.size(), 64);
            QCOMPARE(pkg.recAsset.sha256.size(), 64);
            QVERIFY(pkg.detAsset.size > 0);
            QVERIFY(pkg.recAsset.size > 0);
        }
        QVERIFY(ocrModelPackage(QStringLiteral("zh-Hans")).has_value());
        QVERIFY(ocrModelPackage(QStringLiteral("en")).has_value());
        QVERIFY(!ocrModelPackage(QStringLiteral("xx-unknown")).has_value());
        QVERIFY(ocrDownloadDescription(QStringLiteral("zh-Hans")).contains(QStringLiteral("Apache-2.0")));
    }

    // 2. Negative: missing files, tampered bytes matching size, insecure mirror URL, and SHA-256 mismatch download rejected
    void sha256VerificationAndTamperedDownloadRejection() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString root = tmp.path();

        // Missing -> status false & verify fails
        QVERIFY(!ocrModelStatus(QStringLiteral("zh-Hans"), root).available);
        QVERIFY(!verifyOcrModel(QStringLiteral("zh-Hans"), nullptr, root).succeeded());

        // Pre-populate fake runtime files with exact catalog sizes so installOcrModel skips runtime download
        const QString rtDir = root + QStringLiteral("/onnxruntime-") + runtimeSpec().version;
        for (const auto& rf : runtimeSpec().files)
            writeSized(rtDir + QLatin1Char('/') + rf.fileName, rf.size);

        // Insecure non-loopback HTTP mirror MUST be rejected immediately
        const auto insecure = installOcrModel(
            QStringLiteral("zh-Hans"), nullptr, root, nullptr, QStringLiteral("http://example.invalid/models"));
        QVERIFY(!insecure.succeeded());
        QVERIFY(!insecure.error.isEmpty());

        // Real loopback HTTP server serving tampered bytes -> SHA-256 mismatch MUST reject and NOT activate on disk!
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        connect(&server, &QTcpServer::newConnection, &server, [&server] {
            while (QTcpSocket* sock = server.nextPendingConnection()) {
                connect(sock, &QTcpSocket::readyRead, sock, [sock] {
                    sock->readAll();
                    const QByteArray body(1024, 'Z');
                    const QByteArray resp =
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Length: " + QByteArray::number(body.size()) + "\r\n"
                        "Connection: close\r\n\r\n" + body;
                    sock->write(resp);
                    sock->flush();
                    sock->disconnectFromHost();
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });

        const QString mirror = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
        auto fut = QtConcurrent::run([&] {
            return installOcrModel(QStringLiteral("zh-Hans"), nullptr, root, nullptr, mirror);
        });
        QTRY_VERIFY_WITH_TIMEOUT(fut.isFinished(), 5000);
        const Result tamperedRes = fut.result();
        QVERIFY(!tamperedRes.succeeded());
        QVERIFY(tamperedRes.error.contains(QStringLiteral("SHA-256")));
        QVERIFY(!QFileInfo::exists(ocrDetModelPath(QStringLiteral("zh-Hans"), root)));

        // Even if someone places exact-size tampered files directly on disk, verifyOcrModel rejects SHA-256 mismatch!
        const auto pkg = ocrModelPackage(QStringLiteral("zh-Hans"));
        QVERIFY(pkg.has_value());
        writeSized(ocrDetModelPath(QStringLiteral("zh-Hans"), root), pkg->detAsset.size);
        writeSized(ocrRecModelPath(QStringLiteral("zh-Hans"), root), pkg->recAsset.size);
        const Result verifyTampered = verifyOcrModel(QStringLiteral("zh-Hans"), nullptr, root);
        QVERIFY(!verifyTampered.succeeded());
        QVERIFY(verifyTampered.error.contains(QStringLiteral("SHA-256")));

        // removeOcrModel removes both rec & det cleanly
        QVERIFY(removeOcrModel(QStringLiteral("zh-Hans"), root));
        QVERIFY(!QFileInfo::exists(ocrDetModelPath(QStringLiteral("zh-Hans"), root)));
        QVERIFY(!QFileInfo::exists(ocrRecModelPath(QStringLiteral("zh-Hans"), root)));
    }

    // 3. Negative & happy paths for worker JSON output parsing & inference boundary guards
    void workerOutputParserAndBoundaryGuards() {
        // Happy path: parses valid protocol-4 JSON and clamps boxes into original image bounds
        const QByteArray validJson = R"({
            "protocol": 4,
            "lines": [
                {"text": "第一行标题", "x": 10.5, "y": 20.0, "w": 180.0, "h": 30.0, "score": 0.98},
                {"text": "Line Two", "x": 150.0, "y": 80.0, "w": 200.0, "h": 24.0, "score": 0.91}
            ]
        })";
        const auto parsed = parseOcrWorkerOutput(validJson, QSize(200, 120));
        QVERIFY2(parsed.succeeded(), qPrintable(parsed.error));
        QCOMPARE(parsed.lines.size(), 2);
        QCOMPARE(parsed.lines[0].text, QStringLiteral("第一行标题"));
        QCOMPARE(parsed.lines[0].bounds, QRectF(10.5, 20.0, 180.0, 30.0));
        QCOMPARE(parsed.lines[1].bounds, QRectF(150.0, 80.0, 50.0, 24.0));   // clamped at width 200
        QCOMPARE(parsed.text, QStringLiteral("第一行标题\nLine Two"));

        // Negative parser cases
        QVERIFY(!parseOcrWorkerOutput(QByteArray(), QSize(100, 100)).succeeded());
        QVERIFY(!parseOcrWorkerOutput("{bad", QSize(100, 100)).succeeded());
        QVERIFY(!parseOcrWorkerOutput(R"({"protocol":3,"lines":[]})", QSize(100, 100)).succeeded());
        QVERIFY(!parseOcrWorkerOutput(R"({"protocol":4,"lines":[{"text":"a","x":0,"y":0,"w":-5,"h":10}]})",
                                      QSize(100, 100)).succeeded());

        // Inference boundary guards
        QImage img(64, 64, QImage::Format_RGB888);
        img.fill(Qt::white);
        // Main-thread call rejected
        QVERIFY(!recognizeWithLocalModel(img, QStringLiteral("zh-Hans")).succeeded());
        // Null image rejected
        QVERIFY(!recognizeWithLocalModel(QImage(), QStringLiteral("zh-Hans")).succeeded());
        // Cancelled before start
        std::atomic_bool cancelled{true};
        const auto cancelRes = recognizeWithLocalModel(img, QStringLiteral("zh-Hans"), &cancelled);
        QVERIFY(cancelRes.cancelled);
        // Missing model off GUI thread returns explicit error
        QTemporaryDir emptyRoot;
        QVERIFY(emptyRoot.isValid());
        auto missingFut = QtConcurrent::run([&] {
            return recognizeWithLocalModel(img, QStringLiteral("zh-Hans"), nullptr, emptyRoot.path());
        });
        missingFut.waitForFinished();
        QVERIFY(!missingFut.result().succeeded());
        QVERIFY(!missingFut.result().error.isEmpty());
    }

    // 4. UI E2E: OcrDialog switches to Local ONNX mode, displays Apache-2.0 disclosure,
    //            downloads model, runs recognition, enables canvas selection, and handles errors.
    void ocrDialogLocalOnnxDownloadRecognizeAndCanvasSelection() {
        QImage img(200, 120, QImage::Format_RGB32);
        img.fill(Qt::white);

        auto installed = std::make_shared<std::atomic_bool>(false);
        auto failDownload = std::make_shared<std::atomic_bool>(true);

        OcrDialog::Backend backend;
        backend.availableLanguages = [] { return QVector<OcrLanguage>{}; };
        backend.recognize = [](const QImage&, const QString&) {
            return OcrResult{{}, {}, QStringLiteral("win unused")};
        };
        backend.onnxPackages = [] { return ocrModelPackages(); };
        backend.onnxStatus = [installed](const QString& tag) {
            if (installed->load())
                return Status{true, QStringLiteral("已就绪 (%1)").arg(tag)};
            return Status{false, QStringLiteral("未安装")};
        };
        backend.onnxPendingBytes = [](const QString&) { return qint64(16 * 1000 * 1000); };
        backend.onnxInstall = [installed, failDownload](const QString&, const std::atomic_bool*,
                                                        InstallProgress* prog) -> Result {
            if (prog) {
                prog->total.store(100);
                prog->done.store(50);
                prog->phase.store(int(InstallPhase::Verifying));
            }
            if (failDownload->load())
                return {QStringLiteral("SHA-256 校验失败，已拒绝启用。")};
            installed->store(true);
            return {};
        };
        backend.onnxRecognize = [](const QImage&, const QString& lang, const std::atomic_bool*) {
            OcrResult r;
            r.text = QStringLiteral("ONNX 行 1 (%1)\nONNX 行 2").arg(lang);
            r.lines = {
                {QStringLiteral("ONNX 行 1 (%1)").arg(lang), {{QStringLiteral("ONNX 行 1"), QRectF(10, 10, 120, 24)}}},
                {QStringLiteral("ONNX 行 2"), {{QStringLiteral("ONNX 行 2"), QRectF(10, 50, 120, 24)}}},
            };
            return r;
        };

        OcrDialog dlg(img, backend);
        auto* engine = dlg.findChild<QComboBox*>(QStringLiteral("ocrEngine"));
        auto* downloadBtn = dlg.findChild<QPushButton*>(QStringLiteral("ocrDownloadModel"));
        auto* recognizeBtn = dlg.findChild<QPushButton*>(QStringLiteral("ocrRecognize"));
        auto* selectBtn = dlg.findChild<QPushButton*>(QStringLiteral("ocrSelectOnImage"));
        auto* status = dlg.findChild<QLabel*>(QStringLiteral("ocrStatus"));
        auto* text = dlg.findChild<QPlainTextEdit*>(QStringLiteral("ocrText"));
        QVERIFY(engine && downloadBtn && recognizeBtn && selectBtn && status && text);

        // Switch to Local ONNX mode -> license disclosure shown, Download visible, Recognize disabled
        engine->setCurrentIndex(engine->findData(int(OcrDialog::EngineMode::LocalOnnx)));
        QCOMPARE(dlg.engineMode(), OcrDialog::EngineMode::LocalOnnx);
        QVERIFY(status->text().contains(QStringLiteral("Apache-2.0")));
        QVERIFY(downloadBtn->isVisibleTo(&dlg));
        QVERIFY(!recognizeBtn->isEnabled());

        // First download fails SHA-256 -> explicit Danger message, stays uninstalled
        downloadBtn->click();
        QTRY_COMPARE(dlg.state(), OcrDialog::State::Error);
        QVERIFY(status->text().contains(QStringLiteral("SHA-256")));
        QVERIFY(!recognizeBtn->isEnabled());

        // Second download succeeds -> Ready, Recognize enabled, Download hidden
        failDownload->store(false);
        downloadBtn->click();
        QTRY_COMPARE(dlg.state(), OcrDialog::State::Ready);
        QVERIFY(recognizeBtn->isEnabled());
        QVERIFY(!downloadBtn->isVisibleTo(&dlg));

        // Run recognition -> produces lines with original-image coordinates & enables canvas selection!
        recognizeBtn->click();
        QTRY_VERIFY_WITH_TIMEOUT(text->toPlainText().contains(QStringLiteral("ONNX 行 1 (zh-Hans)")), 3000);
        QVERIFY(selectBtn->isEnabled());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(OcrOnnxBackend, OcrOnnxBackendTest)
#include "OcrOnnxBackendTest.moc"
