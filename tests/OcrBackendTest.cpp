#include "OcrEngine.h"
#include "OcrEngineBackend.h"

#include <QtTest>
#include <QFont>
#include <QImage>
#include <QPainter>

using janus::ocr::OcrEngine;

class OcrBackendTest final : public QObject {
    Q_OBJECT
private slots:
    void spiBackendIdentityAndErrorHandling() {
        auto backend = janus::ocr::detail::createPlatformOcrBackend();
        QVERIFY(backend != nullptr);
        QVERIFY(!backend->backendId().empty());
#ifdef Q_OS_MACOS
        QCOMPARE(QString::fromStdString(backend->backendId()), QStringLiteral("apple.vision"));
#elif defined(Q_OS_WIN)
        QCOMPARE(QString::fromStdString(backend->backendId()), QStringLiteral("winrt.ocr"));
#elif defined(Q_OS_LINUX)
        QCOMPARE(QString::fromStdString(backend->backendId()), QStringLiteral("onnx.local"));
#endif
        std::string err;
        janus::spi::PixelBufferView emptyView{};
        const auto emptyLines = backend->recognize(emptyView, "", err);
        QVERIFY(emptyLines.empty());
        QVERIFY(!err.empty());
    }

#ifdef Q_OS_MACOS
    void visionBackendRecognizesEnglishPixelBuffer() {
        auto backend = janus::ocr::detail::createPlatformOcrBackend();
        QVERIFY(backend != nullptr);
        const auto langs = backend->supportedLanguages();
        QVERIFY(!langs.empty());
        bool hasEnglish = false;
        for (const auto& tag : langs) {
            if (QString::fromStdString(tag).startsWith(QStringLiteral("en"), Qt::CaseInsensitive)) {
                hasEnglish = true;
                break;
            }
        }
        QVERIFY(hasEnglish);

        QImage img(960, 220, QImage::Format_RGBA8888);
        img.fill(Qt::white);
        QPainter painter(&img);
        painter.setPen(Qt::black);
        QFont font;
        font.setPixelSize(76);
        font.setBold(true);
        painter.setFont(font);
        painter.drawText(img.rect().adjusted(24, 20, -24, -20), Qt::AlignCenter,
                         QStringLiteral("JANUS 42"));
        painter.end();

        janus::spi::PixelBufferView view{};
        view.width = uint32_t(img.width());
        view.height = uint32_t(img.height());
        view.strideBytes = uint32_t(img.bytesPerLine());
        view.format = janus::spi::PixelFormat::Rgba8888;
        view.bytes = std::span<const uint8_t>(img.constBits(), size_t(img.sizeInBytes()));

        std::string err;
        const auto lines = backend->recognize(view, "en-US", err);
        QVERIFY2(err.empty(), err.c_str());
        QVERIFY(!lines.empty());
        QString combined;
        for (const auto& line : lines) {
            combined += QString::fromStdString(line.text) + QLatin1Char(' ');
            QVERIFY(line.w > 0.0 && line.h > 0.0);
        }
        const QString upper = combined.simplified().toUpper();
        QVERIFY2(upper.contains(QStringLiteral("JANUS")), qPrintable(combined));
        QVERIFY2(upper.contains(QStringLiteral("42")), qPrintable(combined));
    }
#endif
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(OcrBackend, OcrBackendTest)
#include "OcrBackendTest.moc"
