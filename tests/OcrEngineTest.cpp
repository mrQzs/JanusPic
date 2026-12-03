#include "OcrEngine.h"

#include <QtConcurrent/QtConcurrentRun>
#include <QtTest>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>

using janus::ocr::OcrEngine;

class OcrEngineTest final : public QObject {
    Q_OBJECT
private slots:
    void rejectsNullImage() {
        const auto result = OcrEngine::recognize({});
        QVERIFY(!result.ok());
        QVERIFY(!result.error.isEmpty());
    }

    void languageInventoryHasStableTags() {
        QSet<QString> tags;
        for (const auto& language : OcrEngine::availableLanguages()) {
            QVERIFY(!language.tag.trimmed().isEmpty());
            QVERIFY(!language.displayName.trimmed().isEmpty());
            QVERIFY(!tags.contains(language.tag));
            tags.insert(language.tag);
        }
    }

    void recognizesBlankUsingInstalledPackOffGuiThread() {
        const auto languages = OcrEngine::availableLanguages();
        if (languages.isEmpty())
            QSKIP("Windows OCR language pack is not installed");
        QImage image(640, 320, QImage::Format_RGB32);
        image.fill(Qt::white);
        const QString tag = languages.first().tag;
        auto future = QtConcurrent::run([image, tag]() {
            return OcrEngine::recognize(image, tag);
        });
        future.waitForFinished();
        const auto result = future.result();
        QVERIFY2(result.ok(), qPrintable(result.error));
        QVERIFY(result.text.trimmed().isEmpty());
        QVERIFY(result.lines.isEmpty());
    }

    void recognizesSyntheticEnglishOffGuiThread() {
        QVERIFY2(QFontDatabase::families().contains(QStringLiteral("Arial"), Qt::CaseInsensitive),
                 "Synthetic OCR input needs Arial; set QT_QPA_FONTDIR for offscreen tests");
        QString englishTag;
        for (const auto& language : OcrEngine::availableLanguages()) {
            if (language.tag.startsWith(QStringLiteral("en-"),
                                        Qt::CaseInsensitive)) {
                englishTag = language.tag;
                break;
            }
        }
        if (englishTag.isEmpty())
            QSKIP("Windows English OCR language pack is not installed");

        QImage image(1000, 220, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.setPen(Qt::black);
        QFont font(QStringLiteral("Arial"), 72);
        font.setBold(true);
        painter.setFont(font);
        painter.drawText(image.rect().adjusted(30, 20, -30, -20),
                         Qt::AlignCenter, QStringLiteral("JANUS 42"));
        painter.end();

        auto future = QtConcurrent::run([image, englishTag]() {
            return OcrEngine::recognize(image, englishTag);
        });
        future.waitForFinished();
        const auto result = future.result();
        QVERIFY2(result.ok(), qPrintable(result.error));
        const QString compact = result.text.simplified().toUpper();
        QVERIFY2(compact.contains(QStringLiteral("JANUS")),
                 qPrintable(result.text));
        QVERIFY2(compact.contains(QStringLiteral("42")),
                 qPrintable(result.text));
        QVERIFY(!result.lines.isEmpty());
        QVERIFY(!result.lines.first().words.isEmpty());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUI_MAIN(OcrEngine, OcrEngineTest)
#include "OcrEngineTest.moc"
