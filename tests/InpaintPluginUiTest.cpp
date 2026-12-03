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
    if (!dialog) return QStringLiteral("Inpaint dialog was unexpectedly destroyed");
    const auto* status = dialog->findChild<QLabel*>(QStringLiteral("inpaintStatus"));
    return QStringLiteral("maskGeneration=%1 available=%2 busy=%3 ready=%4 rejected=%5 status=%6")
        .arg(dialog->property("maskGeneration").toULongLong())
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
    const QString path = directory.filePath(QStringLiteral("inpaint-source.png"));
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
        : config(QStringLiteral("JanusPicTest"), QStringLiteral("InpaintPluginUi")),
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
            if (entry.metadata.id == QStringLiteral("com.janus.ai-inpaint"))
                active = entry.state == plugin::PluginState::Active;
        if (!active) return false;
        edit = context.services()->get<uikit::IImageEditUiService>();
        undo = window->findChild<QAction*>(QStringLiteral("actEditUndo"));
        auto* opened = window->findChild<QAction*>(QStringLiteral("actFileRename"));
        if (!edit || !undo || !opened || !context.navigator()->setCurrent(path)
            || !context.document()->open(path)) return false;
        return waitUntil([&] {
            command = test::findPluginActionByText(window.get(), QStringLiteral("AI 消除"));
            return command && opened->isEnabled() && !edit->currentImage().isNull();
        }, QDeadlineTimer(5000));
    }
    QDialog* dialog() const {
        return window->findChild<QDialog*>(QStringLiteral("inpaintDialog"));
    }
};

bool copyAsset(const QString& source, const QString& destination) {
    return QFileInfo::exists(source)
        && QDir().mkpath(QFileInfo(destination).absolutePath())
        && QFile::copy(source, destination);
}

} // namespace

class InpaintPluginUiTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void missingModelMaskHistoryAndInstallFailure();
    void realPreviewApplyUndoStaleVersionAndCancel();
};

void InpaintPluginUiTest::initTestCase() {
    QStringList directories = QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
#ifdef Q_OS_WIN
    const QString windowsDirectory = qEnvironmentVariable("WINDIR");
    if (!windowsDirectory.isEmpty()) directories.prepend(QDir(windowsDirectory).filePath(QStringLiteral("Fonts")));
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

void InpaintPluginUiTest::missingModelMaskHistoryAndInstallFailure() {
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QDir directory(temporary.path());
    const ModelRootScope root(directory.filePath(QStringLiteral("models")));
    const QString path = writeFixture(directory, QSize(320, 240));
    QVERIFY(!path.isEmpty());
    Host host(directory);
    QVERIFY(host.open(path));
    const QImage original = host.edit->currentImage();
    QPointer<QAction> command(host.command);
    host.command->trigger();
    QPointer<QDialog> dialog(host.dialog());
    QVERIFY(dialog);
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    auto* canvas = dialog->findChild<QWidget*>(QStringLiteral("inpaintCanvas"));
    auto* preview = dialog->findChild<QPushButton*>(QStringLiteral("inpaintPreview"));
    auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("inpaintApply"));
    auto* install = dialog->findChild<QPushButton*>(QStringLiteral("inpaintInstallModel"));
    auto* undo = dialog->findChild<QPushButton*>(QStringLiteral("inpaintUndo"));
    auto* redo = dialog->findChild<QPushButton*>(QStringLiteral("inpaintRedo"));
    auto* clear = dialog->findChild<QPushButton*>(QStringLiteral("inpaintClear"));
    auto* brush = dialog->findChild<QPushButton*>(QStringLiteral("inpaintBrush"));
    auto* erase = dialog->findChild<QPushButton*>(QStringLiteral("inpaintErase"));
    auto* status = dialog->findChild<QLabel*>(QStringLiteral("inpaintStatus"));
    QVERIFY(canvas && preview && apply && install && undo && redo && clear && brush && erase && status);
    QVERIFY(!dialog->property("modelAvailable").toBool());
    QVERIFY(!dialog->property("hasSelection").toBool());
    QVERIFY(!preview->isEnabled());
    QVERIFY(!apply->isEnabled());
    QVERIFY(!undo->isEnabled());
    const QPoint center = canvas->rect().center();
    QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, center);
    QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, center + QPoint(20, 0));
    QVERIFY(dialog->property("hasSelection").toBool());
    QVERIFY(dialog->property("planAllowed").toBool());
    QVERIFY(undo->isEnabled());
    QVERIFY(clear->isEnabled());
    QVERIFY(!preview->isEnabled());
    QVERIFY(!status->text().isEmpty());
    undo->click();
    QVERIFY(!dialog->property("hasSelection").toBool());
    QVERIFY(redo->isEnabled());
    redo->click();
    QVERIFY(dialog->property("hasSelection").toBool());
    erase->click();
    QVERIFY(erase->isChecked());
    QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, center);
    clear->click();
    QVERIFY(!dialog->property("hasSelection").toBool());
    QVERIFY(!dialog->property("planAllowed").toBool());
    QTest::keyClick(dialog, Qt::Key_Z, Qt::ControlModifier);
    QVERIFY(dialog->property("hasSelection").toBool());
    QVERIFY(dialog->property("historyBytes").toLongLong() <= 32 * 1024 * 1024);
    QCOMPARE(host.edit->currentImage(), original);
    QVERIFY(!host.undo->isEnabled());

    const QString blockedPath = directory.filePath(QStringLiteral("blocked-root"));
    QFile blocker(blockedPath);
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    QCOMPARE(blocker.write("x"), qint64(1));
    blocker.close();
    {
        const ModelRootScope blockedRoot(blockedPath);
        install->click();
        QVERIFY(dialog->property("busy").toBool());
        QVERIFY(!brush->isEnabled());
        QVERIFY(!apply->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(!dialog->property("busy").toBool(), 5000);
        QCOMPARE(status->text(), qtTrId("无法创建模型目录。"));
        QVERIFY(install->isEnabled());
        QVERIFY(brush->isEnabled());
        QVERIFY(!apply->isEnabled());
        QVERIFY(dialog->property("hasSelection").toBool());
    }
    dialog->reject();
    QTRY_VERIFY(dialog.isNull());
    host.command->trigger();
    dialog = host.dialog();
    QVERIFY(dialog);
    dialog->reject();
    QTRY_VERIFY(dialog.isNull());
    QCOMPARE(host.edit->currentImage(), original);
    QVERIFY(!host.undo->isEnabled());
    host.plugins->unloadAll();
    QTRY_VERIFY(command.isNull());
    QVERIFY(!host.dialog());
}

void InpaintPluginUiTest::realPreviewApplyUndoStaleVersionAndCancel() {
    const QString assetRoot = qEnvironmentVariable("JANUS_AI_SMOKE_ASSETS");
    if (assetRoot.isEmpty()) QSKIP("Set JANUS_AI_SMOKE_ASSETS for the offline production-model inpaint UI smoke.");
    const QDeadlineTimer deadline(170000);
    const QDir assets(assetRoot);
    QVERIFY(assets.exists());
    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QDir directory(temporary.path());
    const QString models = directory.filePath(QStringLiteral("models"));
    const ModelRootScope root(models);
    const auto& spec = ai::modelSpec(ai::ModelId::Inpainting);
    QVERIFY(copyAsset(assets.filePath(spec.asset.fileName), ai::modelPath(ai::ModelId::Inpainting, models)));
    for (const auto& file : ai::runtimeSpec().files)
        QVERIFY(copyAsset(assets.filePath(file.archivePath),
            QDir(QFileInfo(ai::runtimePath(models)).absolutePath()).filePath(file.fileName)));
    const auto state = ai::status(ai::ModelId::Inpainting, models);
    QVERIFY2(state.available, qPrintable(state.message));
    const QString path = writeFixture(directory, QSize(160, 128), true);
    QVERIFY(!path.isEmpty());
    Host host(directory);
    QVERIFY(host.open(path));
    const QImage original = host.edit->currentImage().copy();
    QVERIFY(original.depth() >= 64);
    auto draw = [](QDialog* dialog, QPoint offset = {}) {
        auto* view = dialog->findChild<QPushButton*>(QStringLiteral("inpaintViewMask"));
        auto* canvas = dialog->findChild<QWidget*>(QStringLiteral("inpaintCanvas"));
        if (!view || !canvas) return false;
        view->click();
        QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, canvas->rect().center() + offset);
        return dialog->property("hasSelection").toBool();
    };
    auto previewButton = [](QDialog* dialog) {
        return dialog->findChild<QPushButton*>(QStringLiteral("inpaintPreview"));
    };
    host.command->trigger();
    QPointer<QDialog> dialog(host.dialog());
    QVERIFY(dialog);
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    QVERIFY(!dialog->property("previewReady").toBool());
    QVERIFY(draw(dialog));
    auto* preview = previewButton(dialog);
    QVERIFY(preview && preview->isEnabled());
    preview->click();
    QVERIFY(dialog->property("busy").toBool());
    QVERIFY2(waitUntil([&] { return dialog->property("previewReady").toBool()
                                   && !dialog->property("busy").toBool(); }, deadline, 60000),
             qPrintable(diagnostic(dialog)));
    auto* apply = dialog->findChild<QPushButton*>(QStringLiteral("inpaintApply"));
    auto* originalView = dialog->findChild<QPushButton*>(QStringLiteral("inpaintViewOriginal"));
    auto* resultView = dialog->findChild<QPushButton*>(QStringLiteral("inpaintViewResult"));
    QVERIFY(apply && apply->isEnabled() && originalView && resultView);
    originalView->click();
    QVERIFY(originalView->isChecked());
    resultView->click();
    QVERIFY(resultView->isChecked());
    QCOMPARE(host.edit->currentImage(), original);
    QVERIFY(!host.undo->isEnabled());
    QDir().mkpath(assets.filePath(QStringLiteral("samples")));
    QVERIFY(dialog->grab().save(assets.filePath(QStringLiteral("samples/inpaint-dialog.png"))));
    apply->click(); // Full-size preview is the final result; no second inference.
    QVERIFY(waitUntil([&] { return dialog.isNull(); }, deadline));
    const QImage output = host.edit->currentImage();
    QCOMPARE(output.size(), original.size());
    QCOMPARE(output.format(), QImage::Format_RGBA64);
    QCOMPARE(output.pixelColor(0, 0), original.pixelColor(0, 0));
    QCOMPARE(output.pixelColor(80, 64).rgba64().alpha(), original.pixelColor(80, 64).rgba64().alpha());
    QVERIFY(host.undo->isEnabled());
    host.undo->trigger();
    QVERIFY(waitUntil([&] { return host.edit->currentImage() == original; }, deadline));

    host.command->trigger();
    dialog = host.dialog();
    QVERIFY(dialog);
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    QVERIFY(draw(dialog));
    preview = previewButton(dialog);
    preview->click();
    QVERIFY2(waitUntil([&] { return dialog->property("previewReady").toBool(); }, deadline, 60000),
             qPrintable(diagnostic(dialog)));
    QImage changed = original.copy();
    changed.setPixelColor(0, 0, Qt::green);
    QVERIFY(host.edit->applyImage(changed, host.edit->captureSnapshot().version));
    apply = dialog->findChild<QPushButton*>(QStringLiteral("inpaintApply"));
    QVERIFY(apply && apply->isEnabled());
    apply->click();
    QVERIFY(dialog->property("commitRejected").toBool());
    QVERIFY(dialog->isVisible());
    QVERIFY(!apply->isEnabled());
    QCOMPARE(host.edit->currentImage(), changed);
    dialog->reject();
    QVERIFY(waitUntil([&] { return dialog.isNull(); }, deadline));
    host.undo->trigger();
    QVERIFY(waitUntil([&] { return host.edit->currentImage() == original; }, deadline));

    host.command->trigger();
    dialog = host.dialog();
    QVERIFY(dialog);
    QVERIFY(QTest::qWaitForWindowExposed(dialog));
    QVERIFY(draw(dialog));
    preview = previewButton(dialog);
    preview->click();
    QVERIFY(dialog->property("busy").toBool());
    // A fresh stroke invalidates and cancels in-flight output.
    QVERIFY(draw(dialog, QPoint(50, 0)));
    QVERIFY2(waitUntil([&] { return !dialog->property("busy").toBool(); }, deadline, 10000),
             qPrintable(diagnostic(dialog)));
    QVERIFY(!dialog->property("previewReady").toBool());
    apply = dialog->findChild<QPushButton*>(QStringLiteral("inpaintApply"));
    QVERIFY(!apply->isEnabled());
    QVERIFY(preview->isEnabled());
    preview->click();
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
JANUS_SUITE_MAIN_FUNC(InpaintPluginUi) {
    QApplication application(argc, argv);
    InpaintPluginUiTest testCase;
    return QTest::qExec(&testCase, argc, argv);
}

#include "InpaintPluginUiTest.moc"


