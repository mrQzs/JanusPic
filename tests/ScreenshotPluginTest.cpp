#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/ScopedContextFactory.h"
#include "janus/plugin/CommandRegistry.h"
#include "janus/plugin/EventBus.h"
#include "janus/plugin/PluginManager.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/uikit/IHostUiService.h"

#include "../plugins/screenshot/src/ScreenshotPlugin.cpp"

#include <QtTest>
#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QImage>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <memory>

using namespace janus;

namespace {

struct ScreenshotPluginTestAccess {
    static void beginCapture(ScreenshotPlugin& plugin, uikit::ScreenshotMode mode) {
        plugin.beginCapture(mode);
    }
    static void importCapture(ScreenshotPlugin& plugin, QWidget* owner, const QImage& image) {
        plugin.importCapture(owner, image);
    }
    static void openStoredCapture(ScreenshotPlugin& plugin, QWidget* owner, const QString& path) {
        plugin.openStoredCapture(owner, path);
    }
    static QString callStoreCapture(const QImage& image, QString* error) {
        return storeCapture(image, error);
    }
    static bool deliverAction(ScreenshotPlugin& plugin, const QImage& image,
                              uikit::ScreenshotAction action) {
        auto* session = plugin.m_capture.data();
        if (!session || !session->isActive()) return false;
        emit session->captureRequested(image, action);
        plugin.destroyCapture();
        return true;
    }
    static bool deliverFailed(ScreenshotPlugin& plugin, const QString& message) {
        auto* session = plugin.m_capture.data();
        if (!session || !session->isActive()) return false;
        emit session->failed(message);
        plugin.destroyCapture();
        return true;
    }
    static bool hasSession(const ScreenshotPlugin& plugin) { return plugin.m_capture != nullptr; }
    // Environment-ended session (display change / session lock): ScreenshotCapture::finishCancelled
    // emits cancelNotice then cancelled().
    static bool deliverCancelNotice(ScreenshotPlugin& plugin, const QString& message) {
        auto* session = plugin.m_capture.data();
        if (!session || !session->isActive()) return false;
        emit session->cancelNotice(message);
        emit session->cancelled();
        plugin.destroyCapture();
        return true;
    }
    // User cancel (Esc): cancelled() only, never a notice.
    static bool deliverCancelled(ScreenshotPlugin& plugin) {
        auto* session = plugin.m_capture.data();
        if (!session || !session->isActive()) return false;
        emit session->cancelled();
        plugin.destroyCapture();
        return true;
    }
    static bool hasActiveStoreWatcher(const ScreenshotPlugin& plugin) {
        return !plugin.m_storeWatcher.isNull();
    }
    static bool hasPendingAnnotation(const ScreenshotPlugin& plugin) {
        return !plugin.m_pendingAnnotationPath.isEmpty()
            || plugin.m_openedSubscription != 0
            || plugin.m_errorSubscription != 0
            || !plugin.m_annotationTimeout.isNull();
    }
    static QString pendingAnnotationPath(const ScreenshotPlugin& plugin) {
        return plugin.m_pendingAnnotationPath;
    }
};

QImage solidImage(Qt::GlobalColor color, QSize size = {32, 24}) {
    QImage image(size, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}

class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};

class FakeHostUiService final : public uikit::IHostUiService {
public:
    QWidget* window = nullptr;
    mutable int hostWindowCalls = 0;
    int captureBusyCalls = 0;
    bool captureBusyReturn = false;
    QStringList statusMessages;
    QStringList queuedCommands;
    QStringList keptPaths;

    QWidget* hostWindow() const override {
        ++hostWindowCalls;
        return window;
    }
    void showStatusMessage(const QString& text, int timeoutMs = 0) override {
        Q_UNUSED(timeoutMs);
        statusMessages.append(text);
    }
    void queuePluginCommand(const QString& commandId) override {
        queuedCommands.append(commandId);
    }
    void showEditFeedback(const QString& kind, const QString& title,
                          const QString& detail = {},
                          const QString& commandId = {}) override {
        Q_UNUSED(kind);
        Q_UNUSED(title);
        Q_UNUSED(detail);
        Q_UNUSED(commandId);
    }
    bool showCaptureBusy() override {
        ++captureBusyCalls;
        return captureBusyReturn;
    }
    void showKeptCapture(const QString& path) override {
        keptPaths.append(path);
    }
};

class FakeDocumentChangeUiService final : public uikit::IDocumentChangeUiService {
public:
    std::function<bool(const QString&)> onConfirm;
    QStringList targets;

    bool confirmDocumentChange() override {
        return confirmDocumentChangeTo({});
    }
    bool confirmDocumentChangeTo(const QString& targetName) override {
        targets.append(targetName);
        return onConfirm ? onConfirm(targetName) : true;
    }
};

class FakeDocumentSession final : public core::IDocumentSession {
public:
    bool openResult = true;
    quint64 revision = 1;
    QString openedPath;
    QStringList openCalls;
    bool opened = false;

    bool open(const QString& filePath) override {
        openCalls.append(filePath);
        if (!openResult) return false;
        opened = true;
        openedPath = filePath;
        ++revision;
        return true;
    }
    void close() override {
        opened = false;
        openedPath.clear();
        ++revision;
    }
    bool isOpen() const noexcept override { return opened; }
    QString currentPath() const override { return openedPath; }
    QImage currentImage() const override { return {}; }
    void prefetch(const QStringList&) override {}
    void setCacheBudget(qint64, qint64) override {}
    void invalidate(const QString&) override {}
    void setDecodeThreads(int) override {}
    void setViewportHint(const QSize&) override {}
    bool currentIsDownscaled() const override { return false; }
    void requestFullResolution() override {}
    QImage decodeCurrentFullSync() override { return {}; }
    int pageCount() const override { return 1; }
    int currentPage() const override { return 0; }
    void setCurrentPage(int) override {}
    qint64 cacheUsedBytes() const override { return 0; }
    qint64 cacheBudgetBytes() const override { return 0; }
    quint64 stateRevision() const override { return revision; }
};

class FakeDirectoryNavigator final : public core::IDirectoryNavigator {
public:
    QStringList setCurrentCalls;
    QString current;

    bool setCurrent(const QString& seedPath) override {
        setCurrentCalls.append(seedPath);
        current = seedPath;
        return true;
    }
    QString next() override { return {}; }
    QString previous() override { return {}; }
    QString first() override { return {}; }
    QString last() override { return {}; }
    QString currentPath() const override { return current; }
    int index() const override { return current.isEmpty() ? -1 : 0; }
    int count() const override { return current.isEmpty() ? 0 : 1; }
    QStringList entries() const override { return current.isEmpty() ? QStringList{} : QStringList{current}; }
    bool refresh() override { return !current.isEmpty(); }
    void setSortMode(const QString&, bool) override {}
    QString sortMode() const override { return {}; }
    bool sortDescending() const override { return false; }
    void setNameFilter(const QString&) override {}
    QString nameFilter() const override { return {}; }
    int unfilteredCount() const override { return count(); }
    void setNameFilter(const QString&, NameFilterMode) override {}
    NameFilterMode nameFilterMode() const override { return NameFilterMode::Substring; }
    bool isScanning() const override { return false; }
    bool isArchiveContext() const override { return false; }
    QString archiveDisplayName() const override { return {}; }
    std::shared_ptr<void> archiveSessionHandle() const override { return {}; }
};

class TestCoreContext final : public core::ICoreContext {
public:
    core::IDocumentSession* doc = nullptr;
    core::IDirectoryNavigator* nav = nullptr;
    plugin::IServiceLocator* svc = nullptr;
    plugin::IEventBus* bus = nullptr;
    plugin::ICommandRegistry* cmd = nullptr;
    base::IConfigStore* cfg = nullptr;

    core::IDocumentSession* document() const noexcept override { return doc; }
    core::IImageSourceRegistry* imageSources() const noexcept override { return nullptr; }
    plugin::IServiceLocator* services() const noexcept override { return svc; }
    plugin::IEventBus* eventBus() const noexcept override { return bus; }
    plugin::ICommandRegistry* commands() const noexcept override { return cmd; }
    base::ILogger* logger() const noexcept override { return &base::Logger::instance(); }
    base::IConfigStore* config() const noexcept override { return cfg; }
    core::IDirectoryNavigator* navigator() const noexcept override { return nav; }
};

struct ModalDialogDriver {
    QTimer timer;
    QElapsedTimer elapsed;
    bool expired = false;

    explicit ModalDialogDriver(std::function<void(QWidget*)> respond) {
        elapsed.start();
        QObject::connect(&timer, &QTimer::timeout, [this, respond] {
            QWidget* dialog = QApplication::activeModalWidget();
            if (!dialog) return;
            if (dialog->property("_janus_test_handled").toBool()) return;
            if (elapsed.elapsed() > 5000) {
                expired = true;
                if (auto* d = qobject_cast<QDialog*>(dialog)) d->reject();
                return;
            }
            dialog->setProperty("_janus_test_handled", true);
            respond(dialog);
        });
        timer.start(5);
    }
};

auto isolateTempDir(const QString& path) {
    const QByteArray oldTemp = qgetenv("TEMP");
    const QByteArray oldTmp = qgetenv("TMP");
    const QByteArray oldTmpDir = qgetenv("TMPDIR");
    const bool hadTemp = qEnvironmentVariableIsSet("TEMP");
    const bool hadTmp = qEnvironmentVariableIsSet("TMP");
    const bool hadTmpDir = qEnvironmentVariableIsSet("TMPDIR");
    const QByteArray encoded = QDir::toNativeSeparators(path).toLocal8Bit();
    qputenv("TEMP", encoded);
    qputenv("TMP", encoded);
#ifndef Q_OS_WIN
    qputenv("TMPDIR", encoded);
#endif
    return qScopeGuard([oldTemp, oldTmp, oldTmpDir, hadTemp, hadTmp, hadTmpDir] {
        if (hadTemp) qputenv("TEMP", oldTemp);
        else qunsetenv("TEMP");
        if (hadTmp) qputenv("TMP", oldTmp);
        else qunsetenv("TMP");
#ifndef Q_OS_WIN
        if (hadTmpDir) qputenv("TMPDIR", oldTmpDir);
        else qunsetenv("TMPDIR");
#else
        Q_UNUSED(oldTmpDir);
        Q_UNUSED(hadTmpDir);
#endif
    });
}

auto preserveClipboard() {
    auto prior = std::make_unique<QMimeData>();
    if (const QMimeData* current = QGuiApplication::clipboard()->mimeData()) {
        for (const QString& format : current->formats())
            prior->setData(format, current->data(format));
        if (current->hasImage()) prior->setImageData(current->imageData());
    }
    return qScopeGuard([mime = prior.release()] {
        QGuiApplication::clipboard()->setMimeData(mime);
    });
}

bool hasCommand(const plugin::ICommandRegistry& registry, const QString& id, plugin::Command* out = nullptr) {
    for (const plugin::Command& cmd : registry.all()) {
        if (cmd.id == id) {
            if (out) *out = cmd;
            return true;
        }
    }
    return false;
}

}  // namespace

class ScreenshotPluginTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }

    void pluginManagerLoadsExercisesAndUnloadsRealDll() {
        const QString srcDir = QDir(QCoreApplication::applicationDirPath())
                                   .absoluteFilePath(QStringLiteral("plugins/com.janus.screenshot"));
#ifdef Q_OS_WIN
        const QString pluginBinName = QStringLiteral("screenshot.dll");
#elif defined(Q_OS_MACOS)
        const QString pluginBinName = QStringLiteral("screenshot.dylib");
#else
        const QString pluginBinName = QStringLiteral("screenshot.so");
#endif
        const QString srcDll = QDir(srcDir).absoluteFilePath(pluginBinName);
        const QString srcManifest = QDir(srcDir).absoluteFilePath(QStringLiteral("plugin.json"));
        QVERIFY2(QFileInfo::exists(srcDll), qPrintable(srcDll));
        QVERIFY2(QFileInfo::exists(srcManifest), qPrintable(srcManifest));

        QTemporaryDir tempRoot;
        QVERIFY(tempRoot.isValid());
        const QString isolatedPlugins = tempRoot.filePath(QStringLiteral("plugins"));
        const QString isolatedPluginDir = QDir(isolatedPlugins).absoluteFilePath(QStringLiteral("com.janus.screenshot"));
        QVERIFY(QDir().mkpath(isolatedPluginDir));
        QVERIFY(QFile::copy(srcDll, QDir(isolatedPluginDir).absoluteFilePath(pluginBinName)));
        QVERIFY(QFile::copy(srcManifest, QDir(isolatedPluginDir).absoluteFilePath(QStringLiteral("plugin.json"))));

        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        FakeHostUiService hostUi;
        QWidget owner;
        owner.resize(240, 160);
        owner.show();
        QVERIFY(QTest::qWaitForWindowExposed(&owner));
        hostUi.window = &owner;
        ctx.services()->registerService<uikit::IHostUiService>(&hostUi);

        core::ScopedContextFactory scopedFactory;
        plugin::PluginManager manager(&ctx, &cfg);
        manager.setScopedContextFactory(&scopedFactory);
        manager.requireTrustedPluginIds({QStringLiteral("com.janus.screenshot")});
        manager.scan(isolatedPlugins);

        const QList<plugin::PluginEntry> scanned = manager.entries();
        QCOMPARE(scanned.size(), 1);
        const plugin::PluginMetadata& meta = scanned.first().metadata;
        QCOMPARE(meta.id, QStringLiteral("com.janus.screenshot"));
        QCOMPARE(meta.name, QStringLiteral("Screenshot"));
        QCOMPARE(meta.version, QStringLiteral("1.0.0"));
        QCOMPARE(meta.abi, QStringLiteral("janus-plugin-2.3"));
        QCOMPARE(meta.category, QStringLiteral("tool"));
        QCOMPARE(meta.lazy, false);
        QCOMPARE(meta.load_mode, QStringLiteral("in-process"));
        QCOMPARE(meta.ui_anchors, (QStringList{QStringLiteral("main_menu/plugins")}));
        QCOMPARE(meta.permissions, (QStringList{QStringLiteral("screen-capture"),
                                                QStringLiteral("clipboard-write"),
                                                QStringLiteral("file-write")}));

        QCOMPARE(manager.loadAll(), 1);
        const QList<plugin::PluginEntry> activeEntries = manager.entries();
        QCOMPARE(activeEntries.size(), 1);
        QCOMPARE(activeEntries.first().state, plugin::PluginState::Active);
        QVERIFY2(activeEntries.first().error.isEmpty(), qPrintable(activeEntries.first().error));

        plugin::Command regionCmd;
        QVERIFY(hasCommand(*ctx.commands(), QStringLiteral("com.janus.screenshot.capture-region"), &regionCmd));
        QCOMPARE(regionCmd.shortcut, QStringLiteral("Ctrl+Shift+S"));
        QCOMPARE(regionCmd.anchor, QStringLiteral("main_menu/plugins/tools"));
        QVERIFY(hasCommand(*ctx.commands(), QStringLiteral("com.janus.screenshot.capture-window")));
        QVERIFY(hasCommand(*ctx.commands(), QStringLiteral("com.janus.screenshot.capture-fullscreen")));

        QVERIFY(ctx.commands()->trigger(QStringLiteral("com.janus.screenshot.capture-region")));
        QVERIFY(hostUi.hostWindowCalls >= 1);
        QVERIFY(!owner.isVisible());

        // Unloading mid-capture must cancel the session, restore the hidden owner,
        // and remove all 3 commands.
        manager.unloadAll();
        QVERIFY(owner.isVisible());
        QVERIFY(!hasCommand(*ctx.commands(), QStringLiteral("com.janus.screenshot.capture-region")));
        QVERIFY(!hasCommand(*ctx.commands(), QStringLiteral("com.janus.screenshot.capture-window")));
        QVERIFY(!hasCommand(*ctx.commands(), QStringLiteral("com.janus.screenshot.capture-fullscreen")));
        QTest::qWait(150);
        QVERIFY(owner.isVisible());
    }

    void initializeChecksDependenciesAndRollsBackOnCollision() {
        ScreenshotPlugin plugin;
        QVERIFY(!plugin.initialize(nullptr));

        FakeConfig cfg;
        FakeDocumentSession doc;
        plugin::ServiceLocator services;
        plugin::EventBus bus;
        plugin::CommandRegistry commands;

        TestCoreContext noCmds;
        noCmds.doc = &doc;
        noCmds.svc = &services;
        noCmds.bus = &bus;
        noCmds.cfg = &cfg;
        QVERIFY(!plugin.initialize(&noCmds));

        TestCoreContext noDoc;
        noDoc.cmd = &commands;
        noDoc.svc = &services;
        noDoc.bus = &bus;
        noDoc.cfg = &cfg;
        QVERIFY(!plugin.initialize(&noDoc));

        // Pre-occupy the 3rd command ID so registration fails partway through.
        plugin::Command blocker;
        blocker.id = QStringLiteral("com.janus.screenshot.capture-fullscreen");
        blocker.title = QStringLiteral("Occupied");
        QVERIFY(commands.registerCommand(blocker));

        TestCoreContext validCtx;
        validCtx.doc = &doc;
        validCtx.cmd = &commands;
        validCtx.svc = &services;
        validCtx.bus = &bus;
        validCtx.cfg = &cfg;
        QVERIFY(!plugin.initialize(&validCtx));

        // First two commands must have been rolled back; pre-occupied 3rd stays intact.
        QVERIFY(!hasCommand(commands, QStringLiteral("com.janus.screenshot.capture-region")));
        QVERIFY(!hasCommand(commands, QStringLiteral("com.janus.screenshot.capture-window")));
        QVERIFY(hasCommand(commands, QStringLiteral("com.janus.screenshot.capture-fullscreen")));
    }

    void beginCaptureWarnsWhenHostUiOrWindowMissing() {
        FakeConfig cfg;
        FakeDocumentSession doc;
        plugin::ServiceLocator services;
        plugin::EventBus bus;
        plugin::CommandRegistry commands;

        TestCoreContext ctx;
        ctx.doc = &doc;
        ctx.cmd = &commands;
        ctx.svc = &services;
        ctx.bus = &bus;
        ctx.cfg = &cfg;

        ScreenshotPlugin plugin;
        QVERIFY(plugin.initialize(&ctx));
        const auto cleanupPlugin = qScopeGuard([&] { plugin.shutdown(); });

        int warnings = 0;
        ModalDialogDriver driver([&](QWidget* dlg) {
            if (auto* box = qobject_cast<QMessageBox*>(dlg)) {
                QCOMPARE(box->icon(), QMessageBox::Warning);
                ++warnings;
                box->accept();
            }
        });

        // Case 1: no IHostUiService registered at all.
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QCOMPARE(warnings, 1);
        QVERIFY(!driver.expired);

        // Case 2: IHostUiService registered, but hostWindow() == nullptr.
        FakeHostUiService hostUi;
        services.registerService<uikit::IHostUiService>(&hostUi);
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Window);
        QCOMPARE(warnings, 2);
        QCOMPARE(hostUi.hostWindowCalls, 1);
        QVERIFY(!driver.expired);
    }

    void beginCaptureBusyGuardRespectsHostHookAndFallbackDialog() {
        QTemporaryDir tempRoot;
        QVERIFY(tempRoot.isValid());
        const auto restoreTemp = isolateTempDir(tempRoot.path());
        const auto restoreClip = preserveClipboard();

        FakeConfig cfg;
        FakeDocumentSession doc;
        FakeDirectoryNavigator nav;
        plugin::ServiceLocator services;
        plugin::EventBus bus;
        plugin::CommandRegistry commands;
        FakeHostUiService hostUi;
        FakeDocumentChangeUiService changeGuard;
        changeGuard.onConfirm = [](const QString&) { return false; };

        QWidget owner;
        owner.show();
        hostUi.window = &owner;
        services.registerService<uikit::IHostUiService>(&hostUi);
        services.registerService<uikit::IDocumentChangeUiService>(&changeGuard);

        TestCoreContext ctx;
        ctx.doc = &doc;
        ctx.nav = &nav;
        ctx.cmd = &commands;
        ctx.svc = &services;
        ctx.bus = &bus;
        ctx.cfg = &cfg;

        ScreenshotPlugin plugin;
        QVERIFY(plugin.initialize(&ctx));
        const auto cleanupPlugin = qScopeGuard([&] { plugin.shutdown(); });

        int infoDialogs = 0;
        ModalDialogDriver driver([&](QWidget* dlg) {
            if (auto* box = qobject_cast<QMessageBox*>(dlg)) {
                if (box->icon() == QMessageBox::Information) ++infoDialogs;
                box->accept();
            }
        });

        ScreenshotPluginTestAccess::importCapture(plugin, &owner, solidImage(Qt::blue));
        QVERIFY(ScreenshotPluginTestAccess::hasActiveStoreWatcher(plugin));

        // Host handles busy notification -> no fallback QMessageBox::information.
        hostUi.captureBusyReturn = true;
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QCOMPARE(hostUi.captureBusyCalls, 1);
        QCOMPARE(infoDialogs, 0);

        // Host declines busy notification -> fallback QMessageBox::information shown.
        hostUi.captureBusyReturn = false;
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::FullScreen);
        QCOMPARE(hostUi.captureBusyCalls, 2);
        QCOMPARE(infoDialogs, 1);
        QVERIFY(!driver.expired);

        QTRY_VERIFY_WITH_TIMEOUT(!ScreenshotPluginTestAccess::hasActiveStoreWatcher(plugin), 5000);
        QCOMPARE(hostUi.keptPaths.size(), 1);
        QFile::remove(hostUi.keptPaths.first());
    }

    void storeCaptureCreatesPngAndRejectsNullOrUnwritablePaths() {
        QTemporaryDir tempRoot;
        QVERIFY(tempRoot.isValid());
        const auto restoreTemp = isolateTempDir(tempRoot.path());
        QCOMPARE(QDir::cleanPath(QDir::tempPath()), QDir::cleanPath(tempRoot.path()));

        QString error;
        const QImage valid = solidImage(Qt::darkCyan, {24, 18});
        const QString saved = ScreenshotPluginTestAccess::callStoreCapture(valid, &error);
        QVERIFY2(!saved.isEmpty(), qPrintable(error));
        QVERIFY(error.isEmpty());
        QVERIFY(QFileInfo::exists(saved));
        const QString expectedDir = QDir::cleanPath(tempRoot.path() + QStringLiteral("/JanusPic/screenshots"));
        QCOMPARE(QDir::cleanPath(QFileInfo(saved).absolutePath()), expectedDir);
        QCOMPARE(QImage(saved), valid);
        QVERIFY(QFile::remove(saved));

        // Negative 1: null QImage fails cleanly and leaves no temp file.
        QString nullError;
        const QString nullPath = ScreenshotPluginTestAccess::callStoreCapture(QImage(), &nullError);
        QVERIFY(nullPath.isEmpty());
        QVERIFY(!nullError.isEmpty());
        QVERIFY(QDir(expectedDir).entryList(QDir::Files).isEmpty());

        // Negative 2: regular file blocks JanusPic/screenshots directory creation.
        QTemporaryDir blockedRoot;
        QVERIFY(blockedRoot.isValid());
        {
            QFile blocker(blockedRoot.filePath(QStringLiteral("JanusPic")));
            QVERIFY(blocker.open(QIODevice::WriteOnly));
            blocker.write("block");
        }
        const auto restoreBlocked = isolateTempDir(blockedRoot.path());
        QString dirError;
        const QString blockedPath = ScreenshotPluginTestAccess::callStoreCapture(valid, &dirError);
        QVERIFY(blockedPath.isEmpty());
        QVERIFY(!dirError.isEmpty());
    }

    void copyAndSaveActionsAndSessionFailureBehaveCorrectly() {
        QTemporaryDir tempRoot;
        QVERIFY(tempRoot.isValid());
        const auto restoreTemp = isolateTempDir(tempRoot.path());
        const auto restoreClip = preserveClipboard();

        FakeConfig cfg;
        FakeDocumentSession doc;
        FakeDirectoryNavigator nav;
        plugin::ServiceLocator services;
        plugin::EventBus bus;
        plugin::CommandRegistry commands;
        FakeHostUiService hostUi;

        QWidget owner;
        owner.show();
        hostUi.window = &owner;
        services.registerService<uikit::IHostUiService>(&hostUi);

        TestCoreContext ctx;
        ctx.doc = &doc;
        ctx.nav = &nav;
        ctx.cmd = &commands;
        ctx.svc = &services;
        ctx.bus = &bus;
        ctx.cfg = &cfg;

        ScreenshotPlugin plugin;
        QVERIFY(plugin.initialize(&ctx));
        const auto cleanupPlugin = qScopeGuard([&] { plugin.shutdown(); });

        // 1. Copy action: updates clipboard & status, creates no temp PNG, touches no doc.
        const QImage copyImg = solidImage(Qt::magenta, {20, 14});
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverAction(plugin, copyImg, uikit::ScreenshotAction::Copy));
        QCOMPARE(QGuiApplication::clipboard()->image(), copyImg);
        QCOMPARE(hostUi.statusMessages.size(), 1);
        QCOMPARE(hostUi.statusMessages.first(), QStringLiteral("截图已复制到剪贴板"));
        QCOMPARE(doc.openCalls.size(), 0);
        QVERIFY(!QFileInfo::exists(tempRoot.filePath(QStringLiteral("JanusPic/screenshots"))));

        // 2. Save action cancelled: clean no-op.
        enum class SaveMode { Cancel, AcceptPath };
        SaveMode saveMode = SaveMode::Cancel;
        QString targetSavePath;
        int fileDialogs = 0;
        int warnings = 0;
        QString lastWarningText;
        ModalDialogDriver driver([&](QWidget* dlg) {
            if (auto* fd = qobject_cast<QFileDialog*>(dlg)) {
                ++fileDialogs;
                if (saveMode == SaveMode::Cancel) {
                    fd->reject();
                    return;
                }
                fd->setNameFilter(QStringLiteral("All (*)"));
                auto* edit = fd->findChild<QLineEdit*>(QStringLiteral("fileNameEdit"));
                QVERIFY(edit);
                edit->setText(targetSavePath);
                QMetaObject::invokeMethod(fd, "accept");
            } else if (auto* box = qobject_cast<QMessageBox*>(dlg)) {
                if (box->icon() == QMessageBox::Warning) {
                    ++warnings;
                    lastWarningText = box->text();
                }
                box->accept();
            }
        });

        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverAction(plugin, copyImg, uikit::ScreenshotAction::Save));
        QCOMPARE(fileDialogs, 1);
        QCOMPARE(warnings, 0);
        QCOMPARE(hostUi.statusMessages.size(), 1);
        QTest::qWait(50);

        // 3. Save action accepted: PNG and JPEG both write valid images + status message.
        saveMode = SaveMode::AcceptPath;
        targetSavePath = tempRoot.filePath(QStringLiteral("saved_shot.png"));
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverAction(plugin, copyImg, uikit::ScreenshotAction::Save));
        QCOMPARE(fileDialogs, 2);
        QTRY_COMPARE_WITH_TIMEOUT(hostUi.statusMessages.size(), 2, 5000);
        QVERIFY(QFileInfo::exists(targetSavePath));
        QCOMPARE(QImage(targetSavePath), copyImg);

        targetSavePath = tempRoot.filePath(QStringLiteral("saved_shot.jpg"));
        const QImage jpegImg = solidImage(Qt::red, {20, 14});
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverAction(plugin, jpegImg, uikit::ScreenshotAction::Save));
        QCOMPARE(fileDialogs, 3);
        QTRY_COMPARE_WITH_TIMEOUT(hostUi.statusMessages.size(), 3, 5000);
        QVERIFY(QFileInfo::exists(targetSavePath));
        const QImage loadedJpg(targetSavePath);
        QVERIFY(!loadedJpg.isNull());
        QCOMPARE(loadedJpg.size(), jpegImg.size());

        // 4. Save action to unwritable path (blocked by a regular file): shows warning.
        const QString blocker = tempRoot.filePath(QStringLiteral("not_a_dir"));
        {
            QFile f(blocker);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
        }
        targetSavePath = blocker + QStringLiteral("/fail.png");
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverAction(plugin, copyImg, uikit::ScreenshotAction::Save));
        QCOMPARE(fileDialogs, 4);
        QTRY_COMPARE_WITH_TIMEOUT(warnings, 1, 5000);
        QCOMPARE(hostUi.statusMessages.size(), 3);

        // 5. Session failure signal shows QMessageBox::warning with failure message.
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverFailed(plugin, QStringLiteral("simulated failure")));
        QCOMPARE(warnings, 2);
        QCOMPARE(lastWarningText, QStringLiteral("simulated failure"));
        QVERIFY(!driver.expired);
    }

    void environmentCancelNoticeReachesStatusBarAndUserCancelStaysSilent() {
        QTemporaryDir tempRoot;
        QVERIFY(tempRoot.isValid());
        const auto restoreTemp = isolateTempDir(tempRoot.path());

        FakeConfig cfg;
        FakeDocumentSession doc;
        FakeDirectoryNavigator nav;
        plugin::ServiceLocator services;
        plugin::EventBus bus;
        plugin::CommandRegistry commands;
        FakeHostUiService hostUi;

        QWidget owner;
        owner.show();
        QTRY_VERIFY(owner.isVisible());
        hostUi.window = &owner;
        services.registerService<uikit::IHostUiService>(&hostUi);

        TestCoreContext ctx;
        ctx.doc = &doc;
        ctx.nav = &nav;
        ctx.cmd = &commands;
        ctx.svc = &services;
        ctx.bus = &bus;
        ctx.cfg = &cfg;

        ScreenshotPlugin plugin;
        QVERIFY(plugin.initialize(&ctx));
        const auto cleanupPlugin = qScopeGuard([&] { plugin.shutdown(); });
        QVERIFY(hostUi.statusMessages.isEmpty());

        // 1. A display-layout change ended the session: the registered notice travels
        //    ScreenshotCapture::cancelNotice -> ScreenshotSession -> host status bar, and the
        //    session is torn down.
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::hasSession(plugin));
        QVERIFY(ScreenshotPluginTestAccess::deliverCancelNotice(
            plugin, QStringLiteral("截图已取消：显示器布局已变化")));
        QCOMPARE(hostUi.statusMessages.size(), 1);
        QCOMPARE(hostUi.statusMessages.last(), QStringLiteral("截图已取消：显示器布局已变化"));
        QVERIFY(!ScreenshotPluginTestAccess::hasSession(plugin));

        // 2. A session lock takes the same path with the lock notice.
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverCancelNotice(
            plugin, QStringLiteral("截图已取消：屏幕已锁定")));
        QCOMPARE(hostUi.statusMessages.size(), 2);
        QCOMPARE(hostUi.statusMessages.last(), QStringLiteral("截图已取消：屏幕已锁定"));

        // 3. Negative: a user cancel (Esc) emits cancelled() without a notice -> no status message.
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverCancelled(plugin));
        QCOMPARE(hostUi.statusMessages.size(), 2);
        QVERIFY(!ScreenshotPluginTestAccess::hasSession(plugin));
        QTRY_VERIFY(owner.isVisible());
    }

    void importCaptureAndOpenStoredCaptureCoverAllBranches() {
        QTemporaryDir tempRoot;
        QVERIFY(tempRoot.isValid());
        const auto restoreTemp = isolateTempDir(tempRoot.path());
        const auto restoreClip = preserveClipboard();

        FakeConfig cfg;
        FakeDocumentSession doc;
        FakeDirectoryNavigator nav;
        plugin::ServiceLocator services;
        plugin::EventBus bus;
        plugin::CommandRegistry commands;
        FakeHostUiService hostUi;
        FakeDocumentChangeUiService changeGuard;

        QWidget owner;
        owner.show();
        hostUi.window = &owner;
        services.registerService<uikit::IHostUiService>(&hostUi);
        services.registerService<uikit::IDocumentChangeUiService>(&changeGuard);

        TestCoreContext ctx;
        ctx.doc = &doc;
        ctx.nav = &nav;
        ctx.cmd = &commands;
        ctx.svc = &services;
        ctx.bus = &bus;
        ctx.cfg = &cfg;

        ScreenshotPlugin plugin;
        QVERIFY(plugin.initialize(&ctx));
        const auto cleanupPlugin = qScopeGuard([&] { plugin.shutdown(); });

        int warnings = 0;
        ModalDialogDriver driver([&](QWidget* dlg) {
            if (auto* box = qobject_cast<QMessageBox*>(dlg)) {
                if (box->icon() == QMessageBox::Warning) ++warnings;
                box->accept();
            }
        });

        // 1. Null QImage is ignored.
        QGuiApplication::clipboard()->clear();
        ScreenshotPluginTestAccess::importCapture(plugin, &owner, QImage());
        QVERIFY(!ScreenshotPluginTestAccess::hasActiveStoreWatcher(plugin));
        QVERIFY(QGuiApplication::clipboard()->image().isNull());

        // 2. confirmDocumentChangeTo == false keeps PNG and clipboard and calls showKeptCapture.
        const QImage shot = solidImage(Qt::yellow, {18, 12});
        changeGuard.onConfirm = [](const QString&) { return false; };
        ScreenshotPluginTestAccess::importCapture(plugin, &owner, shot);
        QTRY_COMPARE_WITH_TIMEOUT(hostUi.keptPaths.size(), 1, 5000);
        const QString kept1 = hostUi.keptPaths.takeFirst();
        QVERIFY(QFileInfo::exists(kept1));
        QCOMPARE(QImage(kept1), shot);
        QCOMPARE(QGuiApplication::clipboard()->image(), shot);
        QCOMPARE(doc.openCalls.size(), 0);
        QVERIFY(QFile::remove(kept1));

        // 3. stateRevision changes mid-confirm -> keeps PNG and calls showKeptCapture.
        changeGuard.onConfirm = [&](const QString&) {
            ++doc.revision;
            return true;
        };
        ScreenshotPluginTestAccess::importCapture(plugin, &owner, shot);
        QTRY_COMPARE_WITH_TIMEOUT(hostUi.keptPaths.size(), 1, 5000);
        const QString kept2 = hostUi.keptPaths.takeFirst();
        QVERIFY(QFileInfo::exists(kept2));
        QCOMPARE(doc.openCalls.size(), 0);
        QVERIFY(QFile::remove(kept2));

        // 4. confirm == true + document->open succeeds -> navigator updated, annotation armed;
        // unrelated kDocumentOpened ignored, matching kDocumentOpened queues workbench command.
        changeGuard.onConfirm = [](const QString&) { return true; };
        doc.openResult = true;
        ScreenshotPluginTestAccess::importCapture(plugin, &owner, shot);
        QTRY_COMPARE_WITH_TIMEOUT(doc.openCalls.size(), 1, 5000);
        const QString openedPath = doc.openCalls.takeFirst();
        QCOMPARE(nav.current, openedPath);
        QVERIFY(ScreenshotPluginTestAccess::hasPendingAnnotation(plugin));
        QCOMPARE(ScreenshotPluginTestAccess::pendingAnnotationPath(plugin), QDir::cleanPath(openedPath));

        bus.publish(QString::fromUtf8(core::topics::kDocumentOpened),
                    {{QStringLiteral("path"), tempRoot.filePath(QStringLiteral("other.png"))}});
        QVERIFY(hostUi.queuedCommands.isEmpty());
        QVERIFY(ScreenshotPluginTestAccess::hasPendingAnnotation(plugin));

        bus.publish(QString::fromUtf8(core::topics::kDocumentOpened),
                    {{QStringLiteral("path"), QDir::toNativeSeparators(openedPath)}});
        QCOMPARE(hostUi.queuedCommands, (QStringList{QStringLiteral("com.janus.annotation.workbench")}));
        QVERIFY(!ScreenshotPluginTestAccess::hasPendingAnnotation(plugin));
        QFile::remove(openedPath);

        // 5. kDocumentError for armed path cancels annotation and removes temp PNG.
        hostUi.queuedCommands.clear();
        const QString errorPath = tempRoot.filePath(QStringLiteral("error_armed.png"));
        QVERIFY(shot.save(errorPath, "PNG"));
        ScreenshotPluginTestAccess::openStoredCapture(plugin, &owner, errorPath);
        QCOMPARE(doc.openCalls.size(), 1);
        doc.openCalls.clear();
        QVERIFY(ScreenshotPluginTestAccess::hasPendingAnnotation(plugin));
        bus.publish(QString::fromUtf8(core::topics::kDocumentError),
                    {{QStringLiteral("path"), errorPath}});
        QVERIFY(!ScreenshotPluginTestAccess::hasPendingAnnotation(plugin));
        QVERIFY(!QFileInfo::exists(errorPath));
        QVERIFY(hostUi.queuedCommands.isEmpty());

        // 6. document->open returns false -> cancels annotation, deletes temp PNG, shows warning.
        doc.openResult = false;
        const QString failOpenPath = tempRoot.filePath(QStringLiteral("open_fail.png"));
        QVERIFY(shot.save(failOpenPath, "PNG"));
        ScreenshotPluginTestAccess::openStoredCapture(plugin, &owner, failOpenPath);
        QVERIFY(!ScreenshotPluginTestAccess::hasPendingAnnotation(plugin));
        QVERIFY(!QFileInfo::exists(failOpenPath));
        QCOMPARE(warnings, 1);
        QVERIFY(!driver.expired);

        // 7. deactivate() and shutdown() mid-m_storeWatcher wait cleanly and delete unconsumed PNG.
        const QString shotsDir = tempRoot.filePath(QStringLiteral("JanusPic/screenshots"));
        QDir().mkpath(shotsDir);
        for (const QString& leftover : QDir(shotsDir).entryList(QDir::Files))
            QFile::remove(QDir(shotsDir).filePath(leftover));

        ScreenshotPluginTestAccess::importCapture(plugin, &owner, solidImage(Qt::green, {128, 128}));
        QVERIFY(ScreenshotPluginTestAccess::hasActiveStoreWatcher(plugin));
        plugin.deactivate();
        QVERIFY(!ScreenshotPluginTestAccess::hasActiveStoreWatcher(plugin));
        QVERIFY(QDir(shotsDir).entryList(QDir::Files).isEmpty());

        ScreenshotPluginTestAccess::importCapture(plugin, &owner, solidImage(Qt::darkRed, {128, 128}));
        QVERIFY(ScreenshotPluginTestAccess::hasActiveStoreWatcher(plugin));
        plugin.shutdown();
        QVERIFY(!ScreenshotPluginTestAccess::hasActiveStoreWatcher(plugin));
        QVERIFY(QDir(shotsDir).entryList(QDir::Files).isEmpty());
    }

    void openInViewerActionOpensDirectlyWithoutAnnotationPopup() {
        QTemporaryDir tempRoot;
        QVERIFY(tempRoot.isValid());
        const auto restoreTemp = isolateTempDir(tempRoot.path());
        const auto restoreClip = preserveClipboard();

        FakeConfig cfg;
        cfg.set(QStringLiteral("screenshot/library/enabled"), false);
        FakeDocumentSession doc;
        FakeDirectoryNavigator nav;
        plugin::ServiceLocator services;
        plugin::EventBus bus;
        plugin::CommandRegistry commands;
        FakeHostUiService hostUi;
        FakeDocumentChangeUiService changeGuard;

        QWidget owner;
        owner.show();
        hostUi.window = &owner;
        services.registerService<uikit::IHostUiService>(&hostUi);
        services.registerService<uikit::IDocumentChangeUiService>(&changeGuard);

        TestCoreContext ctx;
        ctx.doc = &doc;
        ctx.nav = &nav;
        ctx.cmd = &commands;
        ctx.svc = &services;
        ctx.bus = &bus;
        ctx.cfg = &cfg;

        ScreenshotPlugin plugin;
        QVERIFY(plugin.initialize(&ctx));
        const auto cleanupPlugin = qScopeGuard([&] { plugin.shutdown(); });

        // 1. Happy path: OpenInViewer opens image in MainWindow directly with ZERO annotation popup!
        const QImage viewerImg = solidImage(Qt::darkGreen, {30, 22});
        changeGuard.onConfirm = [](const QString&) { return true; };
        doc.openResult = true;

        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverAction(
            plugin, viewerImg, uikit::ScreenshotAction::OpenInViewer));
        QTRY_COMPARE_WITH_TIMEOUT(doc.openCalls.size(), 1, 5000);
        const QString openedPath = doc.openCalls.takeFirst();
        QCOMPARE(nav.current, openedPath);
        QCOMPARE(QGuiApplication::clipboard()->image(), viewerImg);

        // Even after kDocumentOpened fires, NO annotation workbench popup is armed or queued!
        QVERIFY(!ScreenshotPluginTestAccess::hasPendingAnnotation(plugin));
        bus.publish(QString::fromUtf8(core::topics::kDocumentOpened),
                    {{QStringLiteral("path"), QDir::toNativeSeparators(openedPath)}});
        QVERIFY(hostUi.queuedCommands.isEmpty());
        QVERIFY(!hostUi.statusMessages.isEmpty());
        QCOMPARE(hostUi.statusMessages.last(), QStringLiteral("已在看图器中打开截图"));
        QFile::remove(openedPath);

        // 2. Negative path: confirmDocumentChangeTo == false preserves temp PNG via showKeptCapture
        //    and never queues annotation popup.
        changeGuard.onConfirm = [](const QString&) { return false; };
        ScreenshotPluginTestAccess::beginCapture(plugin, uikit::ScreenshotMode::Region);
        QVERIFY(ScreenshotPluginTestAccess::deliverAction(
            plugin, viewerImg, uikit::ScreenshotAction::OpenInViewer));
        QTRY_COMPARE_WITH_TIMEOUT(hostUi.keptPaths.size(), 1, 5000);
        const QString kept = hostUi.keptPaths.takeFirst();
        QVERIFY(QFileInfo::exists(kept));
        QCOMPARE(doc.openCalls.size(), 0);
        QVERIFY(hostUi.queuedCommands.isEmpty());
        QVERIFY(QFile::remove(kept));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ScreenshotPlugin, ScreenshotPluginTest)
#include "ScreenshotPluginTest.moc"
