#include "QrCodeEngine.h"

#include <QtTest>
#include <QPainter>
#include <QSet>

using namespace janus::qrcode;

class QrCodeEngineTest final : public QObject {
    Q_OBJECT
private slots:
    void rejectsInvalidInputs() {
        const DecodeResult decoded = QrCodeEngine::decode({});
        QVERIFY(!decoded.ok());

        QString error;
        QVERIFY(QrCodeEngine::generate({}, ErrorCorrection::Medium, 512,
                                       &error).isNull());
        QVERIFY(!error.isEmpty());
        QVERIFY(QrCodeEngine::generate(QStringLiteral("x"),
                                       ErrorCorrection::Medium, 12,
                                       &error).isNull());
    }

    void generatesExactCrispImageForEveryCorrectionLevel() {
        const QList<ErrorCorrection> levels{
            ErrorCorrection::Low, ErrorCorrection::Medium,
            ErrorCorrection::Quartile, ErrorCorrection::High};
        for (const ErrorCorrection level : levels) {
            QString error;
            const QImage image = QrCodeEngine::generate(
                QStringLiteral("https://janus.example/测试?level=%1")
                    .arg(int(level)), level, 513, &error);
            QVERIFY2(!image.isNull(), qPrintable(error));
            QCOMPARE(image.size(), QSize(513, 513));
            QCOMPARE(image.pixelColor(0, 0), QColor(Qt::white));

            const DecodeResult decoded = QrCodeEngine::decode(image);
            QVERIFY2(decoded.ok(), qPrintable(decoded.error));
            QCOMPARE(decoded.codes.size(), 1);
            QCOMPARE(decoded.codes.first().text,
                     QStringLiteral("https://janus.example/测试?level=%1")
                         .arg(int(level)));
            QVERIFY(decoded.codes.first().validUtf8);
            QCOMPARE(decoded.codes.first().corners.size(), 4);
        }
    }

    void recognizesMultipleCodes() {
        QString error;
        const QImage first = QrCodeEngine::generate(
            QStringLiteral("JANUS-FIRST"), ErrorCorrection::Medium, 420,
            &error);
        QVERIFY2(!first.isNull(), qPrintable(error));
        const QImage second = QrCodeEngine::generate(
            QStringLiteral("https://example.test/second"),
            ErrorCorrection::High, 420, &error);
        QVERIFY2(!second.isNull(), qPrintable(error));

        QImage canvas(1000, 520, QImage::Format_RGB32);
        canvas.fill(Qt::white);
        QPainter painter(&canvas);
        painter.drawImage(QPoint(40, 50), first);
        painter.drawImage(QPoint(540, 50), second);
        painter.end();

        const DecodeResult decoded = QrCodeEngine::decode(canvas);
        QVERIFY2(decoded.ok(), qPrintable(decoded.error));
        QCOMPARE(decoded.codes.size(), 2);
        QSet<QString> texts;
        for (const auto& code : decoded.codes) texts.insert(code.text);
        QVERIFY(texts.contains(QStringLiteral("JANUS-FIRST")));
        QVERIFY(texts.contains(QStringLiteral("https://example.test/second")));
    }

    void preservesEmbeddedNullFromClipboardText() {
        const QString payload = QStringLiteral("JANUS") + QChar::Null
                                + QStringLiteral("QR");
        QString error;
        const QImage image = QrCodeEngine::generate(
            payload, ErrorCorrection::Medium, 512, &error);
        QVERIFY2(!image.isNull(), qPrintable(error));

        const DecodeResult decoded = QrCodeEngine::decode(image);
        QVERIFY2(decoded.ok(), qPrintable(decoded.error));
        QCOMPARE(decoded.codes.size(), 1);
        QCOMPARE(decoded.codes.first().text, payload);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(QrCodeEngine, QrCodeEngineTest)
#include "QrCodeEngineTest.moc"
