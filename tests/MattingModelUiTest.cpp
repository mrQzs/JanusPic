// Opt-in, offline smoke: real plugin menu -> both ONNX preview modes ->
// portrait Apply -> full-size transparent image -> host Undo.
// Set JANUS_AI_SMOKE_ASSETS to a verified local ai-assets directory to run.

#include "MenuTestSupport.h"

#include "janus/ai/ModelStore.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/IMattingService.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/ui/MainWindow.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDeadlineTimer>
#include <QDebug>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QImage>
#include <QLabel>
#include <QPixmap>
#include <QPointer>
#include <QPushButton>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>

#include <algorithm>

using namespace janus;

namespace {
// B7-01:抠图模式是三张单选卡,按 Mode 枚举序(纯色 0 / 通用 1 / 人像 2)。
QPushButton* modeCard(QWidget* dialog, int mode) {
    static const char* const names[] = {"matModeClassic", "matModeGeneral", "matModePortrait"};
    return dialog ? dialog->findChild<QPushButton*>(QLatin1String(names[mode])) : nullptr;
}

class ModelRootScope final {
public:
    explicit ModelRootScope(const QString& path)
        : m_wasSet(qEnvironmentVariableIsSet("JANUS_AI_MODEL_ROOT")),
          m_previous(qgetenv("JANUS_AI_MODEL_ROOT")) {
        qputenv("JANUS_AI_MODEL_ROOT", path.toUtf8());
    }
    ~ModelRootScope() {
        if (m_wasSet) qputenv("JANUS_AI_MODEL_ROOT", m_previous);
        else qunsetenv("JANUS_AI_MODEL_ROOT");
    }

private:
    bool m_wasSet;
    QByteArray m_previous;
};

bool copyAsset(const QString& source, const QString& destination) {
    return QFileInfo::exists(source)
        && QDir().mkpath(QFileInfo(destination).absolutePath())
        && QFile::copy(source, destination);
}

// One shared deadline bounds all async waits; a slow first preview cannot
// silently turn each subsequent wait into another full two-minute allowance.
template <class Predicate>
bool waitUntil(Predicate predicate, const QDeadlineTimer& testDeadline,
               qint64 maximumWaitMs = 5000) {
    QDeadlineTimer phaseDeadline(std::min(maximumWaitMs, testDeadline.remainingTime()));
    while (!predicate()) {
        if (testDeadline.hasExpired() || phaseDeadline.hasExpired()) return false;
        QTest::qWait(25);
    }
    return true;
}

QString dialogDiagnostic(const QDialog* dialog) {
    if (!dialog) return QStringLiteral("The model dialog was destroyed before preview completion");
    const auto* status = dialog->findChild<QLabel*>(QStringLiteral("matStatus"));
    return QStringLiteral("mode=%1 available=%2 busy=%3 previewReady=%4 status=%5")
        .arg(dialog->property("modelMode").toInt())
        .arg(dialog->property("modelAvailable").toBool())
        .arg(dialog->property("busy").toBool())
        .arg(dialog->property("previewReady").toBool())
        .arg(status ? status->text() : QStringLiteral("missing status widget"));
}

} // namespace

class MattingModelUiTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void realModelsPreviewApplyAndUndo();
};

void MattingModelUiTest::initTestCase() {
    // The offscreen platform may not discover installed Windows fonts by
    // family name. Register an actual CJK font file for this test's screenshot;
    // the product's font selection and hosts without that font stay unchanged.
    QStringList directories = QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
#ifdef Q_OS_WIN
    const QString windowsDirectory = qEnvironmentVariable("WINDIR");
    if (!windowsDirectory.isEmpty())
        directories.prepend(QDir(windowsDirectory).filePath(QStringLiteral("Fonts")));
#endif
    directories.removeDuplicates();
    const QStringList fileNames{QStringLiteral("msyh.ttc"), QStringLiteral("simhei.ttf"),
                                QStringLiteral("NotoSansCJK-Regular.ttc")};
    for (const QString& directory : directories) {
        for (const QString& fileName : fileNames) {
            const QString path = QDir(directory).filePath(fileName);
            if (!QFileInfo::exists(path)) continue;
            const int fontId = QFontDatabase::addApplicationFont(path);
            if (fontId < 0) continue;
            const QStringList families = QFontDatabase::applicationFontFamilies(fontId);
            if (families.isEmpty()) continue;
            QFont font;
            font.setFamilies(families);
            font.setPointSize(9);
            QApplication::setFont(font);
            qInfo().noquote() << "Model UI smoke CJK font:" << families.join(QStringLiteral(", "));
            return;
        }
    }
    qInfo("No optional CJK font file was found; keeping the test platform's default font");
}

void MattingModelUiTest::realModelsPreviewApplyAndUndo() {
    const QString assetRoot = qEnvironmentVariable("JANUS_AI_SMOKE_ASSETS");
    if (assetRoot.isEmpty())
        QSKIP("Set JANUS_AI_SMOKE_ASSETS to opt into the offline production-model UI smoke.");

    // Leave time for plugin/worker teardown within the 120-second CTest limit.
    const QDeadlineTimer deadline(110000);
    const QDir assets(assetRoot);
    QVERIFY2(assets.exists(), "JANUS_AI_SMOKE_ASSETS must name an existing directory");
    const QString sourcePath = assets.absoluteFilePath(
        QStringLiteral("samples/portrait-pexels-5965592.jpg"));
    const QImage fixture(sourcePath);
    QVERIFY2(!fixture.isNull(), qPrintable(QStringLiteral("Missing portrait fixture: %1").arg(sourcePath)));
    QVERIFY(fixture.width() >= 1000);
    QVERIFY(fixture.height() >= 600);

    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QDir testDirectory(temporary.path());
    const QString models = testDirectory.absoluteFilePath(QStringLiteral("models"));
    const ModelRootScope modelRoot(models);
    for (const auto id : {ai::ModelId::GeneralMatting, ai::ModelId::PortraitMatting}) {
        const auto& spec = ai::modelSpec(id);
        const QString source = assets.absoluteFilePath(spec.asset.fileName);
        QVERIFY2(copyAsset(source, ai::modelPath(id, models)), qPrintable(source));
    }
    const QString runtimeDirectory = QFileInfo(ai::runtimePath(models)).absolutePath();
    for (const auto& file : ai::runtimeSpec().files) {
        const QString source = assets.absoluteFilePath(file.archivePath);
        const QString destination = QDir(runtimeDirectory).absoluteFilePath(file.fileName);
        QVERIFY2(copyAsset(source, destination), qPrintable(source));
    }
    for (const auto id : {ai::ModelId::GeneralMatting, ai::ModelId::PortraitMatting}) {
        const auto available = ai::status(id, models);
        QVERIFY2(available.available, qPrintable(available.message));
    }

    base::ConfigStore config(QStringLiteral("JanusPicTest"),
                             QStringLiteral("MattingModelUi"));
    config.set(QStringLiteral("plugins/favorites/dbPath"),
               testDirectory.absoluteFilePath(QStringLiteral("favorites.db")));
    config.sync();
    core::CoreContext context(&base::Logger::instance(), &config);
    context.registerBuiltinImageSources();
    ui::MainWindow window(&context);
    window.resize(1200, 850);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window, 5000));

    plugin::PluginManager plugins(&context);
    plugins.scan(QDir(QCoreApplication::applicationDirPath())
                     .absoluteFilePath(QStringLiteral("plugins")));
    QVERIFY(plugins.loadAll() >= 1);
    bool mattingActive = false;
    for (const auto& entry : plugins.entries()) {
        if (entry.metadata.id == QStringLiteral("com.janus.ai-matting"))
            mattingActive = entry.state == plugin::PluginState::Active;
    }
    QVERIFY2(mattingActive, "The real matting plugin must be active");
    QVERIFY(context.services()->get<plugin::IMattingService>());
    auto* edit = context.services()->get<uikit::IImageEditUiService>();
    auto* openedProbe = window.findChild<QAction*>(QStringLiteral("actFileRename"));
    auto* undo = window.findChild<QAction*>(QStringLiteral("actEditUndo"));
    QVERIFY(edit);
    QVERIFY(openedProbe);
    QVERIFY(undo);
    QVERIFY(context.navigator()->setCurrent(sourcePath));
    QVERIFY(context.document()->open(sourcePath));
    QVERIFY(waitUntil([&] {
        return !edit->currentImage().isNull()
            && edit->currentImage().size() == fixture.size() && openedProbe->isEnabled();
    }, deadline));
    const QImage original = edit->currentImage().copy();
    QVERIFY(!undo->isEnabled());

    QAction* command = nullptr;
    QVERIFY(waitUntil([&] {
        command = test::findPluginActionByText(&window, QStringLiteral("抠图 / 移除背景"));
        return command != nullptr;
    }, deadline));
    QPointer<QAction> commandGuard(command);
    command->trigger();
    QPointer<QDialog> dialog;
    QVERIFY(waitUntil([&] {
        dialog = window.findChild<QDialog*>(QStringLiteral("mattingDialog"));
        return dialog && dialog->isVisible();
    }, deadline));
    auto* mode = dialog->findChild<QWidget*>(QStringLiteral("matMode"));
    auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("matApply"));
    auto* install = dialog->findChild<QPushButton*>(QStringLiteral("matInstallModel"));
    QVERIFY(mode);
    QVERIFY(apply);
    QVERIFY(install);
    QVERIFY(modeCard(dialog, 0) && modeCard(dialog, 1) && modeCard(dialog, 2));

    // The real mode items store Classic=0, General=1, Portrait=2. Changing the
    // selection must invalidate the old generation before accepting a preview.
    // No install button is clicked: all assets came from the local fixture.
    for (const int modelMode : {1, 2}) {
        QVERIFY(modeCard(dialog, modelMode));
        modeCard(dialog, modelMode)->click();
        QCOMPARE(dialog->property("modelMode").toInt(), modelMode);
        QVERIFY(dialog->property("modelAvailable").toBool());
        QVERIFY(!dialog->property("previewReady").toBool());
        QVERIFY(!apply->isEnabled());
        // Installed models retain a visible repair/reinstall action. It is
        // disabled while a preview is pending or running, then enabled again.
        QVERIFY(install->isVisible());
        QCOMPARE(install->text(), qtTrId("重新安装…"));
        QVERIFY(!install->isEnabled());
        const bool ready = waitUntil([&] {
            return dialog && dialog->property("previewReady").toBool()
                && !dialog->property("busy").toBool() && apply->isEnabled();
        }, deadline, 90000);
        QVERIFY2(ready, qPrintable(dialogDiagnostic(dialog)));
        QCOMPARE(dialog->property("modelMode").toInt(), modelMode);
        QVERIFY(install->isEnabled());
        // previewReady is set only after the canvas image contains both
        // foreground and removed background; each model must really produce it.
        QCOMPARE(edit->currentImage(), original);
        QVERIFY(!undo->isEnabled());
    }

    const QString screenshot = assets.absoluteFilePath(QStringLiteral("samples/native-dialog.png"));
    if (!dialog->grab().save(screenshot))
        qWarning("Could not save the optional model-dialog screenshot");

    // Complete the Portrait path through the plugin and host's edit service.
    apply->click();
    QVERIFY(dialog);
    QVERIFY(dialog->property("busy").toBool());
    QVERIFY(!apply->isEnabled());
    const bool applied = waitUntil([&] {
        return dialog.isNull() && undo->isEnabled()
            && edit->currentImage().hasAlphaChannel();
    }, deadline, 90000);
    QVERIFY2(applied, "Portrait Apply did not complete before the shared smoke deadline");
    const QImage result = edit->currentImage();
    QCOMPARE(result.size(), original.size());
    QVERIFY(result.hasAlphaChannel());
    QVERIFY(result.pixelColor(0, 0).alpha() < 8);
    QVERIFY(result.pixelColor(result.width() / 2, result.height() * 2 / 3).alpha() > 240);
    qint64 transparent = 0, foreground = 0, partial = 0;
    for (int y = 0; y < result.height(); ++y) {
        for (int x = 0; x < result.width(); ++x) {
            const int alpha = result.pixelColor(x, y).alpha();
            transparent += alpha < 8;
            foreground += alpha > 247;
            partial += alpha >= 8 && alpha <= 247;
        }
    }
    const qint64 pixels = qint64(result.width()) * result.height();
    QVERIFY(transparent > pixels / 10);
    QVERIFY(foreground > pixels / 10);
    QVERIFY(partial > 0);

    undo->trigger();
    QVERIFY(waitUntil([&] {
        return edit->currentImage() == original && !undo->isEnabled();
    }, deadline));

    plugins.unloadAll();
    QVERIFY(waitUntil([&] {
        return context.services()->get<plugin::IMattingService>() == nullptr
            && commandGuard.isNull();
    }, deadline));
    QVERIFY(window.findChild<QDialog*>(QStringLiteral("mattingDialog")) == nullptr);
    QVERIFY(!deadline.hasExpired());
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MattingModelUi) {
    QApplication application(argc, argv);
    MattingModelUiTest testCase;
    return QTest::qExec(&testCase, argc, argv);
}

#include "MattingModelUiTest.moc"
