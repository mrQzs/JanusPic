#include "OcrDialog.h"
#include "OcrSelectDialog.h"

#include <QClipboard>
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGraphicsView>

#include <QComboBox>
#include <QDesktopServices>
#include <QLabel>
#include <QMutex>
#include <QMutexLocker>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopeGuard>
#include <QSemaphore>
#include <QUrl>
#include <QtTest>

#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>

using namespace janus::ocr;

namespace {

struct StubOcr {
    QVector<OcrLanguage> languages{{QStringLiteral("en-US"),
                                    QStringLiteral("English")},
                                   {QStringLiteral("zh-Hans-CN"),
                                    QStringLiteral("Chinese")}};
    QMutex mutex;
    OcrResult result{QStringLiteral("initial text"), {}, {}};
    QString lastLanguage;
    std::atomic_int calls{0};
    std::atomic_bool block{false};
    QSemaphore entered;
    QSemaphore release;

    OcrDialog::Backend backend(const std::shared_ptr<StubOcr>& self) {
        OcrDialog::Backend backend;
        backend.availableLanguages = [self] { return self->languages; };
        backend.recognize = [self](const QImage&, const QString& language) {
            OcrResult result;
            {
                QMutexLocker lock(&self->mutex);
                self->lastLanguage = language;
                result = self->result;
            }
            ++self->calls;
            self->entered.release();
            if (self->block && !self->release.tryAcquire(1, 3000))
                return OcrResult{{}, {}, QStringLiteral("test gate timed out")};
            return result;
        };
        return backend;
    }
};

// 三行文字,每行两个词;坐标是原图像素。
QVector<OcrLine> threeLines() {
    QVector<OcrLine> lines;
    const QStringList texts{QStringLiteral("议程"), QStringLiteral("1. 六种使用模式"), QStringLiteral("2. 品牌升级")};
    for (int i = 0; i < texts.size(); ++i) {
        OcrLine line;
        line.text = texts.at(i);
        line.words = {{texts.at(i).left(1), QRectF(20, 20 + i * 40, 30, 20)},
                      {texts.at(i).mid(1), QRectF(55, 20 + i * 40, 80, 20)}};
        lines << line;
    }
    return lines;
}

QImage inputImage() {
    QImage image(20, 20, QImage::Format_RGB32);
    image.fill(Qt::white);
    return image;
}

template <typename T>
T* widget(OcrDialog& dialog, const char* name) {
    return dialog.findChild<T*>(QString::fromLatin1(name));
}

class SettingsUrlHandler final : public QObject {
    Q_OBJECT
public:
    QList<QUrl> urls;
public slots:
    void open(const QUrl& url) { urls.append(url); }
};

}  // namespace

class OcrDialogTest final : public QObject {
    Q_OBJECT
private slots:
    void noLanguageDisablesRecognitionAndShowsSetup() {
        auto stub = std::make_shared<StubOcr>();
        stub->languages.clear();
        OcrDialog dialog(inputImage(), stub->backend(stub));
        QCOMPARE(dialog.state(), OcrDialog::State::NeedsLanguage);
        QCOMPARE(stub->calls.load(), 0);
        QVERIFY(!widget<QPushButton>(dialog, "ocrRecognize")->isEnabled());
        QVERIFY(!widget<QComboBox>(dialog, "ocrLanguage")->isEnabled());
        // B4-05:安装说明不再单独成行,缺语言包由状态条说明。
        QVERIFY(widget<QLabel>(dialog, "ocrStatus")->text().contains(QStringLiteral("未检测到")));
        QVERIFY(widget<QPushButton>(dialog, "ocrInstallLanguage")->isEnabled());
        QVERIFY(widget<QPushButton>(dialog, "ocrRefreshLanguages")->isEnabled());
        if (const QString path = qEnvironmentVariable("JANUS_SNAP_DIR"); !path.isEmpty()) {
            dialog.show();
            QVERIFY(QTest::qWaitForWindowExposed(&dialog));
            QVERIFY(dialog.grab().save(path + QStringLiteral("/ocr-needs-language.png")));
        }
    }

    void languageSettingsOpensOnlyAfterClick() {
        SettingsUrlHandler handler;
        QDesktopServices::setUrlHandler(QStringLiteral("ms-settings"),
                                       &handler, "open");
        const auto reset = qScopeGuard([] {
            QDesktopServices::unsetUrlHandler(QStringLiteral("ms-settings"));
        });
        auto stub = std::make_shared<StubOcr>();
        stub->languages.clear();
        OcrDialog dialog(inputImage(), stub->backend(stub));
        QVERIFY(handler.urls.isEmpty());
        widget<QPushButton>(dialog, "ocrRefreshLanguages")->click();
        QVERIFY(handler.urls.isEmpty());
        widget<QPushButton>(dialog, "ocrInstallLanguage")->click();
        QCOMPARE(handler.urls, QList<QUrl>{
            QUrl(QStringLiteral("ms-settings:regionlanguage"))});
    }

    void settingsFailureKeepsManualInstructions() {
        auto stub = std::make_shared<StubOcr>();
        stub->languages.clear();
        auto backend = stub->backend(stub);
        backend.openLanguageSettings = [] { return false; };
        OcrDialog dialog(inputImage(), std::move(backend));
        widget<QPushButton>(dialog, "ocrInstallLanguage")->click();
        QCOMPARE(dialog.state(), OcrDialog::State::NeedsLanguage);
        QVERIFY(widget<QLabel>(dialog, "ocrStatus")->text()
            .contains(QStringLiteral("手动打开")));
        QVERIFY(!widget<QPushButton>(dialog, "ocrRecognize")->isEnabled());
    }

    void rescanAfterInstallKeepsEditedTextUntilExplicitRecognition() {
        auto stub = std::make_shared<StubOcr>();
        const auto installed = stub->languages;
        stub->languages.clear();
        OcrDialog dialog(inputImage(), stub->backend(stub));
        auto* text = widget<QPlainTextEdit>(dialog, "ocrText");
        text->setPlainText(QStringLiteral("my edited draft"));
        stub->languages = installed;
        widget<QPushButton>(dialog, "ocrRefreshLanguages")->click();
        QCOMPARE(dialog.state(), OcrDialog::State::Ready);
        QCOMPARE(text->toPlainText(), QStringLiteral("my edited draft"));
        QCOMPARE(stub->calls.load(), 0);
        QVERIFY(widget<QPushButton>(dialog, "ocrRecognize")->isEnabled());
        QVERIFY(!widget<QLabel>(dialog, "ocrStatus")->text().contains(QStringLiteral("未检测到")));
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        QCOMPARE(text->toPlainText(), QStringLiteral("initial text"));
        QCOMPARE(stub->calls.load(), 1);
    }

    void rescanKeepsSelectedLanguageAndEdits() {
        auto stub = std::make_shared<StubOcr>();
        OcrDialog dialog(inputImage(), stub->backend(stub));
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        auto* language = widget<QComboBox>(dialog, "ocrLanguage");
        auto* text = widget<QPlainTextEdit>(dialog, "ocrText");
        language->setCurrentIndex(language->findData(QStringLiteral("zh-Hans-CN")));
        text->setPlainText(QStringLiteral("revised result"));
        std::reverse(stub->languages.begin(), stub->languages.end());
        widget<QPushButton>(dialog, "ocrRefreshLanguages")->click();
        QCOMPARE(language->currentData().toString(), QStringLiteral("zh-Hans-CN"));
        QCOMPARE(text->toPlainText(), QStringLiteral("revised result"));
        QCOMPARE(stub->calls.load(), 1);
    }

    void selectedLanguageRemovalRequiresExplicitRetry() {
        auto stub = std::make_shared<StubOcr>();
        OcrDialog dialog(inputImage(), stub->backend(stub));
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        auto* language = widget<QComboBox>(dialog, "ocrLanguage");
        language->setCurrentIndex(language->findData(QStringLiteral("zh-Hans-CN")));
        stub->languages.removeLast();
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        QCOMPARE(stub->calls.load(), 1);
        QCOMPARE(dialog.state(), OcrDialog::State::Ready);
        QVERIFY(widget<QLabel>(dialog, "ocrStatus")->text()
            .contains(QStringLiteral("所选语言包已不可用")));
        QCOMPARE(language->currentData().toString(), QString{});
        language->setCurrentIndex(language->findData(QStringLiteral("en-US")));
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        QCOMPARE(stub->calls.load(), 2);
        QMutexLocker lock(&stub->mutex);
        QCOMPARE(stub->lastLanguage, QStringLiteral("en-US"));
    }

    void lastLanguageRemovalAndReinstallRecoverWithoutDataLoss() {
        auto stub = std::make_shared<StubOcr>();
        OcrDialog dialog(inputImage(), stub->backend(stub));
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        auto* text = widget<QPlainTextEdit>(dialog, "ocrText");
        text->setPlainText(QStringLiteral("keep me"));
        const auto installed = stub->languages;
        stub->languages.clear();
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        QCOMPARE(dialog.state(), OcrDialog::State::NeedsLanguage);
        QCOMPARE(stub->calls.load(), 1);
        QVERIFY(!widget<QPushButton>(dialog, "ocrRecognize")->isEnabled());
        QCOMPARE(text->toPlainText(), QStringLiteral("keep me"));
        stub->languages = installed;
        widget<QPushButton>(dialog, "ocrRefreshLanguages")->click();
        QCOMPARE(dialog.state(), OcrDialog::State::Ready);
        QCOMPARE(text->toPlainText(), QStringLiteral("keep me"));
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        QCOMPARE(stub->calls.load(), 2);
    }

    void recognitionFailurePreservesEditsAndAllowsRetry() {
        auto stub = std::make_shared<StubOcr>();
        OcrDialog dialog(inputImage(), stub->backend(stub));
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        auto* text = widget<QPlainTextEdit>(dialog, "ocrText");
        text->setPlainText(QStringLiteral("keep the edited text"));
        {
            QMutexLocker lock(&stub->mutex);
            stub->result = {{}, {}, QStringLiteral("mock recognition failure")};
        }
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Error);
        QCOMPARE(text->toPlainText(), QStringLiteral("keep the edited text"));
        QCOMPARE(widget<QLabel>(dialog, "ocrStatus")->text(),
                 QStringLiteral("mock recognition failure"));
        QVERIFY(widget<QPushButton>(dialog, "ocrCopy")->isEnabled());
        QVERIFY(widget<QPushButton>(dialog, "ocrSave")->isEnabled());
        QVERIFY(widget<QPushButton>(dialog, "ocrRecognize")->isEnabled());
        {
            QMutexLocker lock(&stub->mutex);
            stub->result = {QStringLiteral("retry succeeded"), {}, {}};
        }
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        QCOMPARE(text->toPlainText(), QStringLiteral("retry succeeded"));
    }

    void recognitionPreventsReentryTextReplacementAndEarlyClose() {
        auto stub = std::make_shared<StubOcr>();
        stub->block = true;
        OcrDialog dialog(inputImage(), stub->backend(stub));
        const auto release = qScopeGuard([stub] { stub->release.release(); });
        dialog.show();
        QVERIFY(stub->entered.tryAcquire(1, 2000));
        QCOMPARE(dialog.state(), OcrDialog::State::Recognizing);
        QVERIFY(widget<QPlainTextEdit>(dialog, "ocrText")->isReadOnly());
        QVERIFY(!widget<QPushButton>(dialog, "ocrRefreshLanguages")->isEnabled());
        QVERIFY(!widget<QPushButton>(dialog, "ocrInstallLanguage")->isEnabled());
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        widget<QPushButton>(dialog, "ocrRefreshLanguages")->click();
        QVERIFY(!dialog.close());
        dialog.reject();
        QVERIFY(dialog.isVisible());
        QCOMPARE(stub->calls.load(), 1);
        stub->release.release();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        QVERIFY(!widget<QPlainTextEdit>(dialog, "ocrText")->isReadOnly());
        QVERIFY(dialog.close());
    }

    // B4-05:引擎超时没回 → 报「30 秒内没有响应」、可重试;那次调用没返回前不许关窗
    // (析构要等它);晚到的结果照样送达。
    void unresponsiveEngineTimesOutAndLateResultStillLands() {
        auto stub = std::make_shared<StubOcr>();
        stub->block = true;
        OcrDialog::Backend backend = stub->backend(stub);
        backend.responseTimeoutMs = 150;
        OcrDialog dialog(inputImage(), backend);
        const auto release = qScopeGuard([stub] { stub->release.release(); });
        QVERIFY(stub->entered.tryAcquire(1, 2000));
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Error);
        QVERIFY(widget<QLabel>(dialog, "ocrStatus")->text().contains(QStringLiteral("30 秒内没有响应")));
        QVERIFY(widget<QPushButton>(dialog, "ocrRecognize")->isEnabled());   // 可以重试
        QVERIFY(!dialog.close());   // 那次调用还没返回
        stub->release.release();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        QVERIFY(dialog.close());
    }

    // B4-T1:识别出带坐标的行后才能「在图上选择…」。
    void selectOnImageNeedsRecognizedLines() {
        auto stub = std::make_shared<StubOcr>();
        OcrDialog dialog(inputImage(), stub->backend(stub));
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        auto* select = widget<QPushButton>(dialog, "ocrSelectOnImage");
        QVERIFY(select && !select->isEnabled());   // 桩结果没有行
        {
            QMutexLocker lock(&stub->mutex);
            stub->result = {QStringLiteral("议程"), threeLines(), {}};
        }
        widget<QPushButton>(dialog, "ocrRecognize")->click();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::Ready);
        QTRY_VERIFY(select->isEnabled());
    }

    // B4-T1:单击一行选中它;Ctrl+A 全选;右栏按识别顺序列出;Ctrl+C 复制右栏文字。
    void selectDialogPicksLinesOnTheCanvas() {
        QImage image(200, 160, QImage::Format_RGB32);
        image.fill(Qt::white);
        OcrSelectDialog dialog(image, threeLines());
        dialog.resize(900, 600);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto* view = dialog.canvas();
        auto* text = dialog.findChild<QPlainTextEdit*>(QStringLiteral("ocrSelectText"));
        auto* copy = dialog.findChild<QPushButton*>(QStringLiteral("ocrSelectCopy"));
        QVERIFY(view && text && copy);
        QCOMPARE(view->scene()->items().size(), 4);   // 图 + 三个行框
        QVERIFY(!copy->isEnabled());

        // 第二行的框中心(原图坐标)映射到视口后单击。
        const QPoint second = view->mapFromScene(QPointF(80, 70));
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, second);
        QCOMPARE(dialog.selectedLines(), QStringList{QStringLiteral("1. 六种使用模式")});
        QCOMPARE(text->toPlainText(), QStringLiteral("1. 六种使用模式"));
        QVERIFY(copy->isEnabled());

        view->setFocus();
        QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(dialog.selectedLines().size(), 3);
        QCOMPARE(text->toPlainText(), QStringLiteral("议程\n1. 六种使用模式\n2. 品牌升级"));
        QCOMPARE(dialog.findChild<QLabel*>(QStringLiteral("ocrSelectCount"))->text(), QStringLiteral("3 行"));

        text->setPlainText(QStringLiteral("改过的文字"));   // 右栏可以先改再复制
        QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier);
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("改过的文字"));
    }

    void languageRemovedDuringRecognitionShowsSetupAfterFailure() {
        auto stub = std::make_shared<StubOcr>();
        stub->block = true;
        stub->result = {{}, {}, QStringLiteral("language removed")};
        OcrDialog dialog(inputImage(), stub->backend(stub));
        const auto release = qScopeGuard([stub] { stub->release.release(); });
        QVERIFY(stub->entered.tryAcquire(1, 2000));
        stub->languages.clear();
        stub->release.release();
        QTRY_COMPARE(dialog.state(), OcrDialog::State::NeedsLanguage);
        QVERIFY(!widget<QPushButton>(dialog, "ocrRecognize")->isEnabled());
        // B4-05:安装说明不再单独成行,缺语言包由状态条说明。
        QVERIFY(widget<QLabel>(dialog, "ocrStatus")->text().contains(QStringLiteral("未检测到")));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(OcrDialog, OcrDialogTest)
#include "OcrDialogTest.moc"
