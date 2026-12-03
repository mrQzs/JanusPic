#include "MenuTestSupport.h"

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDialog>
#include <QDir>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTemporaryDir>

using namespace janus;
using janus::test::findPluginActionByText;

class QrCodePluginUiTest final : public QObject {
    Q_OBJECT
private slots:
    void generatesCopiesAndRecognizesCurrentImage() {
        QTemporaryDir temporary; QVERIFY(temporary.isValid());
        QDir directory(temporary.path());
        base::ConfigStore config(QStringLiteral("JanusPicTest"),
                                 QStringLiteral("QrCodePluginUi"));
        config.set(QStringLiteral("plugins/favorites/dbPath"),
                   directory.absoluteFilePath(QStringLiteral("fav.db")));
        config.sync();
        core::CoreContext context(&base::Logger::instance(), &config);
        context.registerBuiltinImageSources();

        ui::MainWindow window(&context);
        window.resize(1000, 700);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        plugin::PluginManager plugins(&context);
        plugins.scan(QDir(QCoreApplication::applicationDirPath())
                         .absoluteFilePath(QStringLiteral("plugins")));
        QVERIFY(plugins.loadAll() >= 1);

        QAction* generate = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (generate = findPluginActionByText(&window,
                                                QStringLiteral("生成二维码")))
                != nullptr, 5000);
        generate->trigger();

        QDialog* dialog = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (dialog = window.findChild<QDialog*>(
                 QStringLiteral("qrCodeDialog"))) != nullptr
                && dialog->isVisible(), 5000);
        auto* input = dialog->findChild<QPlainTextEdit*>(
            QStringLiteral("qrInput"));
        auto* copyImage = dialog->findChild<QPushButton*>(
            QStringLiteral("qrCopyImage"));
        auto* preview = dialog->findChild<QLabel*>(QStringLiteral("qrPreview"));
        QVERIFY(input && copyImage && preview);

        // B4-06:没有「生成」按钮,输入停顿后自动生成预览。
        const QString payload = QStringLiteral("https://example.test/janus-二维码");
        input->setPlainText(payload);
        QTRY_VERIFY_WITH_TIMEOUT(copyImage->isEnabled(), 2000);
        QVERIFY(!preview->pixmap().isNull());
        QApplication::clipboard()->clear();
        copyImage->click();
        const QImage generated = QApplication::clipboard()->image();
        QVERIFY(!generated.isNull());
        const QString path = directory.absoluteFilePath(QStringLiteral("qr.png"));
        QVERIFY(generated.save(path, "PNG"));

        dialog->close();
        QTRY_VERIFY_WITH_TIMEOUT(
            window.findChild<QDialog*>(QStringLiteral("qrCodeDialog"))
                == nullptr, 5000);

        auto* edit = context.services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);
        QVERIFY(context.navigator()->setCurrent(path));
        QVERIFY(context.document()->open(path));
        QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

        QAction* recognize = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (recognize = findPluginActionByText(
                 &window, QStringLiteral("识别二维码"))) != nullptr, 5000);
        recognize->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(
            (dialog = window.findChild<QDialog*>(
                 QStringLiteral("qrCodeDialog"))) != nullptr, 5000);
        // B4-06:每个二维码一张结果卡(编号 1 起),卡内复制内容 / 打开链接。
        QLabel* decoded = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (decoded = dialog->findChild<QLabel*>(QStringLiteral("qrCardText1"))) != nullptr,
            5000);
        QVERIFY(!dialog->findChild<QLabel*>(QStringLiteral("qrCardText2")));
        auto* copyResult = dialog->findChild<QPushButton*>(
            QStringLiteral("qrCopyResult1"));
        auto* openUrl = dialog->findChild<QPushButton*>(
            QStringLiteral("qrOpenUrl1"));
        QVERIFY(copyResult && openUrl);
        QCOMPARE(decoded->text(), payload);
        QVERIFY(openUrl->isEnabled());
        QApplication::clipboard()->clear();
        copyResult->click();
        QCOMPARE(QApplication::clipboard()->text(), payload);
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(QrCodePluginUi) {
    QApplication application(argc, argv);
    QrCodePluginUiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "QrCodePluginUiTest.moc"
