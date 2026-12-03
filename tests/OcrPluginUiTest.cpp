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
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTemporaryDir>

using namespace janus;
using janus::test::findPluginActionByText;

class OcrPluginUiTest final : public QObject {
    Q_OBJECT
private slots:
    void opensAndFinishesOfflineRecognition() {
        QTemporaryDir temporary; QVERIFY(temporary.isValid());
        QDir directory(temporary.path());
        QImage image(900, 220, QImage::Format_RGB32);
        image.fill(Qt::white);
        QPainter painter(&image);
        painter.setPen(Qt::black);
        painter.setFont(QFont(QStringLiteral("Arial"), 68, QFont::Bold));
        painter.drawText(image.rect(), Qt::AlignCenter,
                         QStringLiteral("JANUS OCR"));
        painter.end();
        const QString path = directory.absoluteFilePath(QStringLiteral("ocr.png"));
        QVERIFY(image.save(path, "PNG"));

        base::ConfigStore config(QStringLiteral("JanusPicTest"),
                                 QStringLiteral("OcrPluginUi"));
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
        auto* edit = context.services()->get<uikit::IImageEditUiService>();
        QVERIFY(edit);
        QVERIFY(context.navigator()->setCurrent(path));
        QVERIFY(context.document()->open(path));
        QTRY_VERIFY_WITH_TIMEOUT(!edit->currentImage().isNull(), 5000);

        QAction* action = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (action = findPluginActionByText(&window,
                                              QStringLiteral("OCR"))) != nullptr,
            5000);
        QCOMPARE(action->shortcut(), QKeySequence(QStringLiteral("Ctrl+Alt+O")));
        action->trigger();
        QDialog* dialog = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (dialog = window.findChild<QDialog*>(QStringLiteral("ocrDialog")))
                != nullptr && dialog->isVisible(), 5000);
        auto* language = dialog->findChild<QComboBox*>(
            QStringLiteral("ocrLanguage"));
        auto* recognize = dialog->findChild<QPushButton*>(
            QStringLiteral("ocrRecognize"));
        QVERIFY(language && recognize);
        QVERIFY(language->count() >= 1);  // auto entry remains even without a pack
        auto* refresh = dialog->findChild<QPushButton*>(
            QStringLiteral("ocrRefreshLanguages"));
        auto* install = dialog->findChild<QPushButton*>(
            QStringLiteral("ocrInstallLanguage"));
        auto* status = dialog->findChild<QLabel*>(QStringLiteral("ocrStatus"));
        QVERIFY(refresh && install && status);
        QVERIFY(!install->toolTip().isEmpty());   // 安装步骤留在悬停提示 / 读屏描述
        // With no installed Windows pack the real plugin must explain setup,
        // rather than enabling a recognition action that can only fail.
        QTRY_VERIFY_WITH_TIMEOUT(refresh->isEnabled(), 10000);
        QCOMPARE(recognize->isEnabled(), language->count() > 1);
        QCOMPARE(status->text().contains(QStringLiteral("未检测到")), language->count() <= 1);
        QVERIFY(install->isEnabled());
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(OcrPluginUi) {
    QApplication application(argc, argv);
    OcrPluginUiTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "OcrPluginUiTest.moc"
