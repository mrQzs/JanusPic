#include "MenuTestSupport.h"

#include "janus/ai/ModelStore.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IImageEditUiService.h"
#include "janus/ui/MainWindow.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDeadlineTimer>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QLabel>
#include <QPointer>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace janus;

namespace {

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

template <class Predicate>
bool waitUntil(Predicate predicate, const QDeadlineTimer& deadline,
               qint64 maximumWaitMs = 5000) {
    QDeadlineTimer phase(std::min(maximumWaitMs, deadline.remainingTime()));
    while (!predicate()) {
        if (deadline.hasExpired() || phase.hasExpired()) return false;
        QTest::qWait(25);
    }
    return true;
}

QString diagnostic(const QDialog* dialog) {
    if (!dialog) return QStringLiteral("Upscale dialog was unexpectedly destroyed");
    const auto* status = dialog->findChild<QLabel*>(QStringLiteral("upscaleStatus"));
    return QStringLiteral("scale=%1 available=%2 busy=%3 ready=%4 rejected=%5 status=%6")
        .arg(dialog->property("scaleFactor").toInt())
        .arg(dialog->property("modelAvailable").toBool())
        .arg(dialog->property("busy").toBool())
        .arg(dialog->property("previewReady").toBool())
        .arg(dialog->property("commitRejected").toBool())
        .arg(status ? status->text() : QStringLiteral("missing status"));
}

QString writeFixture(const QDir& directory, const QSize& size, bool deep = false) {
    QImage image(size, deep ? QImage::Format_RGBA64 : QImage::Format_ARGB32);
    image.fill(deep ? QColor::fromRgba64(22003, 43007, 51011, 40007)
                    : QColor(70, 140, 190));
    if (deep) {
        for (int y = 0; y < size.height(); ++y)
            for (int x = 0; x < size.width(); ++x)
                image.setPixelColor(x, y, QColor::fromRgba64(
                    quint16(5000 + x * 280), quint16(9000 + y * 300),
                    quint16(30000 + ((x / 8 + y / 8) % 2) * 12000), 40007));
    }
    const QString path = directory.filePath(QStringLiteral("upscale-source.png"));
    return image.save(path, "PNG") ? path : QString{};
}

struct Host {
    base::ConfigStore config;
    core::CoreContext context;
    std::unique_ptr<ui::MainWindow> window;
    std::unique_ptr<plugin::PluginManager> plugins;
    uikit::IImageEditUiService* edit = nullptr;
    QAction* undo = nullptr;
    QAction* command = nullptr;

    explicit Host(const QDir& directory)
        : config(QStringLiteral("JanusPicTest"), QStringLiteral("UpscalePluginUi")),
          context(&base::Logger::instance(), &config) {
        config.set(QStringLiteral("plugins/favorites/dbPath"),
                   directory.filePath(QStringLiteral("favorites.db")));
        config.sync();
        context.registerBuiltinImageSources();
        window = std::make_unique<ui::MainWindow>(&context);
        window->resize(1200, 850);
        window->show();
        plugins = std::make_unique<plugin::PluginManager>(&context);
    }
    ~Host() { plugins->unloadAll(); }
    bool open(const QString& path) {
        if (!QTest::qWaitForWindowExposed(window.get(), 5000)) return false;
        plugins->scan(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("plugins")));
        if (plugins->loadAll() < 1) return false;
        bool active = false;
        for (const auto& entry : plugins->entries())
            if (entry.metadata.id == QStringLiteral("com.janus.ai-upscale"))
                active = entry.state == plugin::PluginState::Active;
        if (!active) return false;
        edit = context.services()->get<uikit::IImageEditUiService>();
        undo = window->findChild<QAction*>(QStringLiteral("actEditUndo"));
        auto* opened = window->findChild<QAction*>(QStringLiteral("actFileRename"));
        if (!edit || !undo || !opened || !context.navigator()->setCurrent(path)
            || !context.document()->open(path)) return false;
        return waitUntil([&] {
            command = test::findPluginActionByText(window.get(), QStringLiteral("AI 超分辨率"));
            return command && opened->isEnabled() && !edit->currentImage().isNull();
        }, QDeadlineTimer(5000));
    }
    QDialog* dialog() const {
        return window->findChild<QDialog*>(QStringLiteral("upscaleDialog"));
    }
};

bool copyAsset(const QString& source, const QString& destination) {
    return QFileInfo::exists(source)
        && QDir().mkpath(QFileInfo(destination).absolutePath())
        && QFile::copy(source, destination);
}

} // namespace

class UpscalePluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void missingModelGuardInstallFailureAndEarlyClose();
    void realPreviewApplyUndoStaleVersionAndCancel();
};

void UpscalePluginUiTest::initTestCase() {
    QStringList directories = QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
#ifdef Q_OS_WIN
    const QString windowsDirectory = qEnvironmentVariable("WINDIR");
    if (!windowsDirectory.isEmpty())
        directories.prepend(QDir(windowsDirectory).filePath(QStringLiteral("Fonts")));
#endif
    for (const auto& directory : directories)
        for (const auto& file : {QStringLiteral("msyh.ttc"), QStringLiteral("simhei.ttf"),
                                 QStringLiteral("NotoSansCJK-Regular.ttc")}) {
            const QString path = QDir(directory).filePath(file);
            if (!QFileInfo::exists(path)) continue;
            const int id = QFontDatabase::addApplicationFont(path);
            const auto families = QFontDatabase::applicationFontFamilies(id);
            if (id < 0 || families.isEmpty()) continue;
            QFont font;
            font.setFamilies(families);
            font.setPointSize(9);
            QApplication::setFont(font);
            return;
        }
}

void UpscalePluginUiTest::missingModelGuardInstallFailureAndEarlyClose() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QDir directory(temporary.path());
    const ModelRootScope root(directory.filePath(QStringLiteral("models")));
    // 2x is safe, 4x exceeds the backend's 32 Mi-pixel output guard.
    const QString path = writeFixture(directory, QSize(2048, 1152));
    QVERIFY(!path.isEmpty());
    Host host(directory);
    QVERIFY(host.open(path));
    const QImage original = host.edit->currentImage();
    QPointer<QAction> command(host.command);

    host.command->trigger();
    QPointer<QDialog> early = host.dialog();
    QVERIFY(early);
    early->setAttribute(Qt::WA_DeleteOnClose, false);
    early->reject();
    QVERIFY(!early->isVisible());
    QVERIFY(!early->property("busy").toBool());
    QTest::qWait(250); // Exceeds debounce; a closed dialog must stay sealed.
    QVERIFY(!early->property("busy").toBool());
    host.command->trigger();
    QVERIFY(early.isNull());
    QPointer<QDialog> dialog(host.dialog());
    QVERIFY(dialog);
    auto* scale = dialog->findChild<QWidget*>(QStringLiteral("upscaleScale"));
    auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("upscaleApply"));
    auto* install = dialog->findChild<QPushButton*>(QStringLiteral("upscaleInstallModel"));
    auto* status = dialog->findChild<QLabel*>(QStringLiteral("upscaleStatus"));
    QVERIFY(scale && apply && install && status);
    // B7-02:倍率是 2× / 4× 分段。
    auto* scale2 = dialog->findChild<QPushButton*>(QStringLiteral("upscaleScale2"));
    auto* scale4 = dialog->findChild<QPushButton*>(QStringLiteral("upscaleScale4"));
    QVERIFY(scale2 && scale4);
    QVERIFY(scale2->isChecked());
    QCOMPARE(dialog->property("outputSize").toSize(), QSize(4096, 2304));
    QVERIFY(dialog->property("planAllowed").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("busy").toBool()
                            && install->isEnabled(), 5000);
    QVERIFY(!dialog->property("modelAvailable").toBool());
    QVERIFY(!dialog->property("previewReady").toBool());
    QVERIFY(!apply->isEnabled());
    QVERIFY(!status->text().isEmpty());

    dialog->findChild<QPushButton*>(QStringLiteral("upscaleScale4"))->click();
    QVERIFY(!dialog->property("planAllowed").toBool());
    QVERIFY(!dialog->property("previewReady").toBool());
    QVERIFY(!apply->isEnabled());
    QVERIFY(!dialog->property("busy").toBool());
    auto* dimensions = dialog->findChild<QLabel*>(QStringLiteral("upscaleDimensions"));
    QVERIFY(dimensions);
    QVERIFY(dimensions->text().contains(QStringLiteral("8192")));
    QVERIFY(dimensions->text().contains(QStringLiteral("4608")));
    dialog->findChild<QPushButton*>(QStringLiteral("upscaleScale2"))->click();
    QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("busy").toBool(), 5000);

    const QString blockedPath = directory.filePath(QStringLiteral("blocked-root"));
    QFile blocker(blockedPath);
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    QCOMPARE(blocker.write("x"), qint64(1));
    blocker.close();
    {
        const ModelRootScope blockedRoot(blockedPath);
        QVERIFY(install->isEnabled());
        install->click();
        QVERIFY(dialog->property("busy").toBool());
        QVERIFY(!scale->isEnabled());
        QVERIFY(!apply->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("busy").toBool(), 5000);
        QCOMPARE(status->text(), qtTrId("无法创建模型目录。"));
        QVERIFY(install->isEnabled());
        QVERIFY(scale->isEnabled());
        QVERIFY(!apply->isEnabled());
    }
    QCOMPARE(host.edit->currentImage(), original);
    QVERIFY(!host.undo->isEnabled());
    dialog->reject();
    QTRY_VERIFY_WITH_TIMEOUT(dialog.isNull(), 5000);
    host.plugins->unloadAll();
    QTRY_VERIFY(command.isNull());
    QVERIFY(!host.dialog());
}

void UpscalePluginUiTest::realPreviewApplyUndoStaleVersionAndCancel() {
    const QString assetRoot = qEnvironmentVariable("JANUS_AI_SMOKE_ASSETS");
    if (assetRoot.isEmpty()) QSKIP("Set JANUS_AI_SMOKE_ASSETS for the offline production-model upscale UI smoke.");
    const QDeadlineTimer deadline(110000);
    const QDir assets(assetRoot);
    QVERIFY(assets.exists());
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QDir directory(temporary.path());
    const QString models = directory.filePath(QStringLiteral("models"));
    const ModelRootScope root(models);
    const auto& spec = ai::modelSpec(ai::ModelId::SuperResolution);
    QVERIFY(copyAsset(assets.filePath(spec.asset.fileName),
                      ai::modelPath(ai::ModelId::SuperResolution, models)));
    for (const auto& file : ai::runtimeSpec().files)
        QVERIFY(copyAsset(assets.filePath(file.archivePath),
            QDir(QFileInfo(ai::runtimePath(models)).absolutePath()).filePath(file.fileName)));
    const auto modelState = ai::status(ai::ModelId::SuperResolution, models);
    QVERIFY2(modelState.available, qPrintable(modelState.message));
    const QString path = writeFixture(directory, QSize(180, 144), true);
    QVERIFY(!path.isEmpty());
    Host host(directory);
    QVERIFY(host.open(path));
    const QImage original = host.edit->currentImage().copy();
    QVERIFY(original.depth() >= 64);
    QVERIFY(!host.undo->isEnabled());
    host.command->trigger();
    QPointer<QDialog> dialog(host.dialog());
    QVERIFY(dialog);
    auto* scale = dialog->findChild<QWidget*>(QStringLiteral("upscaleScale"));
    auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("upscaleApply"));
    auto* originalView = dialog->findChild<QPushButton*>(QStringLiteral("upscaleViewOriginal"));
    auto* resultView = dialog->findChild<QPushButton*>(QStringLiteral("upscaleViewResult"));
    QVERIFY(scale && apply && originalView && resultView);
    QVERIFY2(waitUntil([&] { return dialog->property("previewReady").toBool()
                                   && !dialog->property("busy").toBool(); }, deadline, 30000),
             qPrintable(diagnostic(dialog)));
    QCOMPARE(dialog->property("previewSourceSize").toSize(), QSize(128, 128));
    QCOMPARE(dialog->property("previewResultSize").toSize(), QSize(256, 256));
    dialog->findChild<QPushButton*>(QStringLiteral("upscaleScale4"))->click();
    QVERIFY(!dialog->property("previewReady").toBool());
    QVERIFY(!apply->isEnabled());
    QVERIFY2(waitUntil([&] { return dialog->property("previewReady").toBool()
                                   && !dialog->property("busy").toBool(); }, deadline, 30000),
             qPrintable(diagnostic(dialog)));
    QCOMPARE(dialog->property("previewResultSize").toSize(), QSize(512, 512));
    QCOMPARE(dialog->property("outputSize").toSize(), QSize(720, 576));
    originalView->click();
    QVERIFY(originalView->isChecked());
    resultView->click();
    QVERIFY(resultView->isChecked());
    QCOMPARE(host.edit->currentImage(), original);
    QVERIFY(!host.undo->isEnabled());
    QDir().mkpath(assets.filePath(QStringLiteral("samples")));
    QVERIFY(dialog->grab().save(assets.filePath(QStringLiteral("samples/upscale-dialog.png"))));
    apply->click();
    QVERIFY(dialog->property("busy").toBool());
    QVERIFY(!apply->isEnabled());
    QVERIFY(waitUntil([&] { return dialog.isNull(); }, deadline, 30000));
    const QImage output = host.edit->currentImage();
    QCOMPARE(output.size(), QSize(720, 576));
    QCOMPARE(output.format(), QImage::Format_RGBA64);
    QVERIFY(std::abs(int(output.pixelColor(360, 288).rgba64().alpha()) - 40007) <= 1);
    QVERIFY(host.undo->isEnabled());
    host.undo->trigger();
    QVERIFY(waitUntil([&] { return host.edit->currentImage() == original; }, deadline));

    // A second editor changes the same document after the SR snapshot. The
    // completed old result must stay uncommitted and explain the rejection.
    host.command->trigger();
    dialog = host.dialog();
    QVERIFY(dialog);
    QVERIFY2(waitUntil([&] { return dialog->property("previewReady").toBool(); }, deadline, 30000),
             qPrintable(diagnostic(dialog)));
    QImage changed = original.copy();
    changed.setPixelColor(0, 0, Qt::green);
    QVERIFY(host.edit->applyImage(changed, host.edit->captureSnapshot().version));
    apply = dialog->findChild<QPushButton*>(QStringLiteral("upscaleApply"));
    QVERIFY(apply && apply->isEnabled());
    apply->click();
    QVERIFY2(waitUntil([&] { return dialog && dialog->property("commitRejected").toBool(); },
                      deadline, 30000), qPrintable(diagnostic(dialog)));
    QCOMPARE(host.edit->currentImage(), changed);
    QVERIFY(dialog->isVisible());
    QVERIFY(!apply->isEnabled());
    dialog->reject();
    QVERIFY(waitUntil([&] { return dialog.isNull(); }, deadline));
    host.undo->trigger();
    QVERIFY(waitUntil([&] { return host.edit->currentImage() == original; }, deadline));

    // Closing while a full-image task is scheduled seals callbacks and drains
    // the private worker without inserting any partially processed edit.
    host.command->trigger();
    dialog = host.dialog();
    QVERIFY(dialog);
    QVERIFY2(waitUntil([&] { return dialog->property("previewReady").toBool(); }, deadline, 30000),
             qPrintable(diagnostic(dialog)));
    apply = dialog->findChild<QPushButton*>(QStringLiteral("upscaleApply"));
    apply->click();
    QVERIFY(dialog->property("busy").toBool());
    dialog->reject();
    QVERIFY(waitUntil([&] { return dialog.isNull(); }, deadline, 10000));
    QCOMPARE(host.edit->currentImage(), original);
    QVERIFY(!host.undo->isEnabled());
    host.plugins->unloadAll();
    QVERIFY(!host.dialog());
    QVERIFY(!deadline.hasExpired());
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(UpscalePluginUi) {
    QApplication application(argc, argv);
    UpscalePluginUiTest testCase;
    return QTest::qExec(&testCase, argc, argv);
}

#include "UpscalePluginUiTest.moc"
