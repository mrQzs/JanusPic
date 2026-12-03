#include "janus/ui/MainWindow.h"
#include <QHash>
#include <QElapsedTimer>
#include <QPointer>
#include "janus/uikit/IImageEditUiService.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IImageSource.h"
#include "janus/plugin/ServiceLocator.h"
#include "UpdateChecker.h"
// Use the actual plugin and import path, replacing only the captured-pixels
// boundary. No plugin command, save worker, or host guard is mocked.
#include "../plugins/screenshot/src/ScreenshotPlugin.cpp"

#include <QtTest>
#include <QAction>
#include <QFileDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QScopeGuard>
#include <QStatusBar>
#include <future>

using namespace janus;
namespace {
struct ScreenshotPluginTestAccess {
    static bool deliverWithoutScreenAcquisition(ScreenshotPlugin& plugin,
                                                const QImage& image) {
        auto* session = plugin.m_capture.data();
        if (!session || !session->isActive()) return false;
        const QPointer<uikit::ScreenshotSession> lifetime(session);
        // Called synchronously after the real command returns, before the
        // acquisition timer can run. Deliver through the real Qt connection,
        // then destroy the session to cancel its timer and restore its owner.
        session->captured(image);
        plugin.destroyCapture();
        return lifetime.isNull();
    }
};
QObject* childWithClass(QObject* root, const char* name) {
    for (QObject* object : root->findChildren<QObject*>())
        if (object->inherits(name)) return object;
    return nullptr;
}
QImage tile(Qt::GlobalColor color) {
    QImage image(64, 48, QImage::Format_ARGB32);
    image.fill(color);
    return image;
}
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override {
        return values.value(key, fallback);
    }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};
class Pages final : public core::IImageStream {
public:
    QSize size() const noexcept override { return {64, 48}; }
    int frameCount() const noexcept override { return 2; }
    QImage readFrame(int page) override { return tile(page == 0 ? Qt::blue : Qt::green); }
};
class PageSource final : public core::IImageSource {
public:
    bool canHandle(const QByteArray&, const QString& path) const override {
        return path.endsWith(QStringLiteral(".pages"));
    }
    std::unique_ptr<core::IImageStream> open(const QString&) override { return std::make_unique<Pages>(); }
    QStringList supportedExtensions() const override { return {QStringLiteral("pages")}; }
    int priority() const override { return 1000; }
    QString name() const override { return QStringLiteral("unsaved-pages-test"); }
};
struct Env {
    QTemporaryDir temp;
    Config cfg;
    core::CoreContext ctx{&base::Logger::instance(), &cfg};
    ui::MainWindow window{&ctx};
    uikit::IImageEditUiService* edit = ctx.services()->get<uikit::IImageEditUiService>();
    Env() {
        ctx.registerBuiltinImageSources();
        ctx.imageSources()->registerSource(std::make_shared<PageSource>());
    }
    QString image(const QString& name) {
        const auto path = temp.filePath(name);
        if (!tile(Qt::blue).save(path, "PNG")) qFatal("Could not write unsaved fixture");
        return path;
    }
    bool ready(const QString& path) {
        return QTest::qWaitFor([&] {
            const auto snapshot = edit->captureSnapshot();
            return snapshot.isValid() && snapshot.path == path && !ctx.navigator()->isScanning();
        }, 5000);
    }
    bool modify() { return edit->applyImage(tile(Qt::red), edit->captureSnapshot().version); }
};
// Repeated polling handles both native-event scheduling and nested Qt dialogs.
// A guard rejects an unexpectedly left-open dialog rather than hanging CI.
struct DialogDriver {
    QTimer timer;
    QElapsedTimer elapsed;
    bool expired = false;
    explicit DialogDriver(std::function<void(QWidget*)> respond) {
        elapsed.start();
        QObject::connect(&timer, &QTimer::timeout, [this, respond] {
            auto* dialog = QApplication::activeModalWidget();
            if (!dialog) return;
            if (elapsed.elapsed() > 5000) {
                expired = true;
                if (auto* d = qobject_cast<QDialog*>(dialog)) d->reject();
                return;
            }
            respond(dialog);
        });
        timer.start(5);
    }
};
bool press(QWidget* dialog, const char* name) {
    if (auto* button = dialog->findChild<QPushButton*>(QString::fromLatin1(name))) {
        button->click(); return true;
    }
    return false;
}
}

class MainWindowUnsavedTest final : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); }
    void updateCancellationAndLaunchFailureKeepDocument_data() {
        QTest::addColumn<bool>("settings");
        QTest::addColumn<bool>("cancel");
        QTest::newRow("startup-cancel") << false << true;
        QTest::newRow("startup-launch-failure") << false << false;
        QTest::newRow("settings-cancel") << true << true;
        QTest::newRow("settings-launch-failure") << true << false;
    }
    void updateCancellationAndLaunchFailureKeepDocument() {
        QFETCH(bool, settings);
        QFETCH(bool, cancel);
        Env e;
        const QString a = e.image("a.png"), b = e.image("b.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        e.window.show();
        const auto version = e.edit->captureSnapshot().version;
        const quint64 revision = e.ctx.document()->stateRevision();
        const int index = e.ctx.navigator()->index();
        const QString oldAppVersion = QCoreApplication::applicationVersion();
        const auto restoreVersion = qScopeGuard([&] {
            QCoreApplication::setApplicationVersion(oldAppVersion);
        });
        QCoreApplication::setApplicationVersion(QStringLiteral("2.0.0"));
        e.cfg.set("update/endpoint", QUrl::fromLocalFile(
            e.temp.filePath("absent-manifest.json")).toString());
        e.cfg.set("update/checkOnLaunch", true);

        int consentPrompts = 0, leavePrompts = 0, failures = 0;
        bool exercised = false, invoked = true, frozen = false, cancelLaterQuit = false;
        bool rejectedWhilePrompting = false;
        bool frozenEditRejected = false, frozenUndoRejected = false;
        bool frozenNavigationRejected = false, frozenQuitRejected = false;
        QObject* installer = nullptr;
        connect(e.window.statusBar(), &QStatusBar::messageChanged, &e.window,
                [&](const QString& text) {
            if (!text.contains(QStringLiteral("正在启动安装器"))) return;
            frozen = true;
            frozenEditRejected = !e.edit->applyImage(
                tile(Qt::green), e.edit->captureSnapshot().version);
            frozenUndoRejected = !e.edit->undo();
            e.window.openImage(b);
            frozenNavigationRejected = e.window.shownPathForTest() == a;
            e.window.requestQuit();
            frozenQuitRejected = e.window.isVisible();
        });
        DialogDriver driver([&](QWidget* d) {
            // B3-12:离开未保存编辑的确认是品牌 ChoiceDialog(按钮名不变),不再是 QMessageBox。
            if (d->objectName() == QStringLiteral("unsavedEditsBox")) {
                ++leavePrompts;
                rejectedWhilePrompting = !e.edit->applyImage(
                    tile(Qt::green), e.edit->captureSnapshot().version);
                press(d, cancel || cancelLaterQuit ? "cancelLeaveEditedImage" : "discardEdits");
                return;
            }
            if (auto* box = qobject_cast<QMessageBox*>(d)) {
                if (box->standardButtons().testFlag(QMessageBox::Yes)) {
                    ++consentPrompts;
                    box->button(QMessageBox::Yes)->click();
                } else {
                    ++failures;
                    box->accept();
                }
                return;
            }
            if (!settings || exercised) return;
            auto* check = d->findChild<QPushButton*>("checkUpdate");
            if (!check) return;
            exercised = true;
            QTimer::singleShot(0, d, [&, d, check] {
                check->click();
                QObject* checker = childWithClass(d, "janus::ui::UpdateChecker");
                // The local URL is deliberately rejected before any download.
                // This creates the real UI-owned installer and its connections.
                ui::UpdateRelease release;
                release.version = QStringLiteral("999.1.0");
                release.installer = {QUrl::fromLocalFile(e.temp.filePath("never-run.exe")),
                                     QByteArray(64, 'a'), 1, QStringLiteral("authenticode")};
                invoked = checker && QMetaObject::invokeMethod(checker, "releaseAvailable",
                    Qt::DirectConnection, Q_ARG(janus::ui::UpdateRelease, release));
                // B10-02:发现新版本是设置页里的一张卡,点「下载并安装」才建安装器(不再弹确认框)。
                if (auto* go = d->findChild<QPushButton*>("updateInstall")) go->click();
                installer = childWithClass(d, "janus::ui::UpdateInstaller");
                invoked = invoked && installer && QMetaObject::invokeMethod(installer, "ready",
                    Qt::DirectConnection, Q_ARG(QString, e.temp.filePath("never-run.exe")));
                // An unverified/nonexistent artifact cannot launch. A cancelled
                // guard never attempts it; an approved guard fails and unfreezes.
                if (auto* dialog = qobject_cast<QDialog*>(d)) dialog->reject();
            });
        });
        if (settings) {
            QVERIFY(QMetaObject::invokeMethod(&e.window, "onSettings"));
        } else {
            QVERIFY(QMetaObject::invokeMethod(&e.window, "onLaunchUpdateCheck"));
            QObject* checker = e.window.findChild<QObject*>("launchUpdateChecker");
            QVERIFY(checker);
            ui::UpdateRelease release;
            release.version = QStringLiteral("999.1.0");
            release.installer = {QUrl::fromLocalFile(e.temp.filePath("never-run.exe")),
                                 QByteArray(64, 'a'), 1, QStringLiteral("authenticode")};
            QVERIFY(QMetaObject::invokeMethod(checker, "releaseAvailable",
                Qt::DirectConnection, Q_ARG(janus::ui::UpdateRelease, release)));
            // B11-04:发现新版本是非模态的在线更新面板,点「下载并安装」才建安装器。
            auto* panel = e.window.findChild<QDialog*>(QStringLiteral("updateDialog"));
            QVERIFY(panel);
            QVERIFY(press(panel, "updateDialogInstall"));
            installer = childWithClass(&e.window, "janus::ui::UpdateInstaller");
            QVERIFY(installer);
            QVERIFY(QMetaObject::invokeMethod(installer, "ready", Qt::DirectConnection,
                Q_ARG(QString, e.temp.filePath("never-run.exe"))));
            exercised = true;
        }
        QVERIFY(exercised); QVERIFY(invoked); QVERIFY(!driver.expired);
        // 设置页路径的同意与失败都在页内(卡片 / 失败附注),不再弹框。
        // 设置页与启动检查两条路的同意与失败都在页内 / 面板里,不再弹框。
        QCOMPARE(consentPrompts, 0); QCOMPARE(leavePrompts, 1);
        QCOMPARE(failures, 0);
        QVERIFY(rejectedWhilePrompting);
        QCOMPARE(e.ctx.document()->stateRevision(), revision);
        QCOMPARE(e.edit->captureSnapshot().version, version);
        QCOMPARE(e.ctx.navigator()->index(), index);
        QCOMPARE(e.window.shownPathForTest(), a);
        QCOMPARE(e.edit->currentImage(), tile(Qt::red));
        QVERIFY(e.window.isVisible()); QVERIFY(e.window.isWindowModified());
        if (!settings && !cancel) {
            QVERIFY(frozen); QVERIFY(frozenEditRejected); QVERIFY(frozenUndoRejected);
            QVERIFY(frozenNavigationRejected); QVERIFY(frozenQuitRejected);
        } else {
            QVERIFY(!frozen);
        }
        // A rejected/failed update must also clear its exit approval, so the
        // next explicit quit still protects these same unsaved pixels.
        cancelLaterQuit = true;
        e.window.requestQuit();
        QCOMPARE(leavePrompts, 2);
        QVERIFY(e.window.isVisible()); QVERIFY(e.window.isWindowModified());
        // Both cancellation and launch failure must leave normal editing and
        // its original history usable, without marking the image as saved.
        QVERIFY(e.edit->undo()); QCOMPARE(e.edit->currentImage(), tile(Qt::blue));
        QVERIFY(!e.window.isWindowModified());
        QVERIFY(e.edit->redo()); QCOMPARE(e.edit->currentImage(), tile(Qt::red));
        QVERIFY(e.window.isWindowModified());
        QVERIFY(e.edit->applyImage(tile(Qt::green), e.edit->captureSnapshot().version));
        QVERIFY(e.edit->undo()); QCOMPARE(e.edit->currentImage(), tile(Qt::red));
    }
    void cancelledScreenshotSwitchKeepsSavedCaptureAndEditHistory() {
        Env e;
        const QString a = e.image("a.png"); e.image("b.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        e.window.show();
        const auto version = e.edit->captureSnapshot().version;
        const quint64 revision = e.ctx.document()->stateRevision();
        const int index = e.ctx.navigator()->index();
        ScreenshotPlugin plugin;
        QVERIFY(plugin.initialize(&e.ctx));
        const auto shutdown = qScopeGuard([&] { plugin.shutdown(); });
        auto priorClipboard = std::make_unique<QMimeData>();
        if (const QMimeData* current = QGuiApplication::clipboard()->mimeData()) {
            for (const QString& format : current->formats())
                priorClipboard->setData(format, current->data(format));
            if (current->hasImage()) priorClipboard->setImageData(current->imageData());
        }
        const auto restoreClipboard = qScopeGuard([&] {
            QGuiApplication::clipboard()->setMimeData(priorClipboard.release());
        });
        QString savedPath;
        const auto removeOutput = qScopeGuard([&] {
            if (!savedPath.isEmpty()) QFile::remove(savedPath);
        });
        connect(e.window.statusBar(), &QStatusBar::messageChanged, &e.window,
                [&](const QString& message) {
            const QString prefix = QStringLiteral("截图已保留，未切换当前图片：");
            if (message.startsWith(prefix))
                savedPath = QDir::fromNativeSeparators(message.mid(prefix.size()));
        });
        int prompts = 0;
        DialogDriver driver([&](QWidget* d) {
            if (press(d, "cancelLeaveEditedImage")) ++prompts;
        });
        // This is the same host command slot used by the actual plugin action.
        // No event-loop turn occurs before replacing the screen-pixels result.
        QVERIFY(QMetaObject::invokeMethod(&e.window, "onPluginCommand", Qt::DirectConnection,
            Q_ARG(QString, QStringLiteral("com.janus.screenshot.capture-fullscreen"))));
        const QImage captured = tile(Qt::yellow);
        QVERIFY(ScreenshotPluginTestAccess::deliverWithoutScreenAcquisition(plugin, captured));
        QVERIFY(e.window.isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!savedPath.isEmpty(), 5000);
        QVERIFY(!driver.expired); QCOMPARE(prompts, 1);
        QVERIFY(QFileInfo::exists(savedPath));
        QCOMPARE(QImage(savedPath), captured);
        QCOMPARE(QGuiApplication::clipboard()->image(), captured);
        QCOMPARE(e.window.shownPathForTest(), a);
        QCOMPARE(e.ctx.document()->currentPath(), a);
        QCOMPARE(e.ctx.document()->stateRevision(), revision);
        QCOMPARE(e.ctx.navigator()->index(), index);
        QCOMPARE(e.edit->captureSnapshot().version, version);
        QCOMPARE(e.edit->currentImage(), tile(Qt::red));
        QVERIFY(e.window.isVisible()); QVERIFY(e.window.isWindowModified());
        QVERIFY(e.edit->undo()); QCOMPARE(e.edit->currentImage(), tile(Qt::blue));
        QVERIFY(!e.window.isWindowModified());
        QVERIFY(e.edit->redo()); QCOMPARE(e.edit->currentImage(), tile(Qt::red));
        QVERIFY(e.window.isWindowModified());
        // Outlive the cancelled acquisition timer: no late real capture may
        // replace the injected result or reopen a screenshot selector.
        QTest::qWait(150);
        QCOMPARE(prompts, 1);
        for (QWidget* top : QApplication::topLevelWidgets())
            QVERIFY(top->objectName() != QStringLiteral("screenshotCaptureOverlay"));
        QCOMPARE(QGuiApplication::clipboard()->image(), captured);
        QCOMPARE(QImage(savedPath), captured);
    }
    void cancelledNavigationPreservesImageAndNavigator() {
        Env e;
        const auto a = e.image("a.png"); e.image("b.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        const int index = e.ctx.navigator()->index();
        bool prompted = false;
        DialogDriver driver([&](QWidget* d) { prompted |= press(d, "cancelLeaveEditedImage"); });
        QVERIFY(QMetaObject::invokeMethod(&e.window, "onNavNext"));
        QVERIFY(prompted); QVERIFY(!driver.expired);
        QCOMPARE(e.ctx.navigator()->index(), index);
        QCOMPARE(e.window.shownPathForTest(), a);
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(e.window.isWindowModified());
    }
    void documentChangeServiceGuardsPluginsAndRejectsWorkerThread() {
        Env e; const auto a = e.image("a.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        auto* guard = e.ctx.services()->get<uikit::IDocumentChangeUiService>(); QVERIFY(guard);
        QVERIFY(!std::async(std::launch::async, [guard] { return guard->confirmDocumentChange(); }).get());
        DialogDriver driver([](QWidget* d) { press(d, "cancelLeaveEditedImage"); });
        QVERIFY(!guard->confirmDocumentChange());
        QVERIFY(e.window.isWindowModified());
    }
    void cancelledCloseAndTrayResidencyKeepEdits() {
        Env e; const auto a = e.image("a.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify()); e.window.show();
        int prompts = 0;
        DialogDriver driver([&](QWidget* d) { prompts += press(d, "cancelLeaveEditedImage"); });
        QVERIFY(!e.window.close()); QVERIFY(e.window.isVisible());
        QCOMPARE(prompts, 1);
        e.cfg.set("ui/tray/closeToTray", true);
        e.window.setTrayAvailabilityProbe([] { return true; });
        e.window.close();
        QVERIFY(e.window.isResident()); QVERIFY(e.window.isWindowModified());
        QCOMPARE(prompts, 1);
    }
    void cancelledRealQuitDoesNotExitApplicationLoop() {
        Env e; const auto a = e.image("a.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify()); e.window.show();
        DialogDriver driver([](QWidget* d) { press(d, "cancelLeaveEditedImage"); });
        QTimer guard; guard.setSingleShot(true); guard.setInterval(150);
        connect(&guard, &QTimer::timeout, qApp, [] { QCoreApplication::exit(7); });
        QTimer::singleShot(0, &e.window, &ui::MainWindow::requestQuit);
        guard.start();
        QCOMPARE(qApp->exec(), 7);
        QVERIFY(e.window.isVisible()); QVERIFY(e.window.isWindowModified());
        // Cancelling explicit quit must also reset its bypass-tray flag.
        e.cfg.set("ui/tray/closeToTray", true);
        e.window.setTrayAvailabilityProbe([] { return true; });
        e.window.close(); QVERIFY(e.window.isResident());
    }
    void cancelledPageChangeKeepsPageAndHistory() {
        Env e; const auto path = e.image("book.pages");
        e.window.openImage(path); QVERIFY(e.ready(path)); QVERIFY(e.modify());
        auto* next = e.window.findChild<QAction*>("actNextPage"); QVERIFY(next); QVERIFY(next->isEnabled());
        DialogDriver driver([](QWidget* d) { press(d, "cancelLeaveEditedImage"); });
        next->trigger();
        QCOMPARE(e.ctx.document()->currentPage(), 0);
        QVERIFY(e.window.isWindowModified());
        QVERIFY(e.edit->undo()); QVERIFY(!e.window.isWindowModified());
    }
    void cancelledSaveKeepsCurrentImage() {
        Env e; const auto a = e.image("a.png"), b = e.image("b.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        bool fileDialog = false;
        DialogDriver driver([&](QWidget* d) {
            if (press(d, "saveEditedCopy")) return;
            if (auto* f = qobject_cast<QFileDialog*>(d)) { fileDialog = true; f->reject(); }
        });
        e.window.openImage(b);
        QVERIFY(fileDialog); QVERIFY(!driver.expired);
        QCOMPARE(e.window.shownPathForTest(), a); QVERIFY(e.window.isWindowModified());
    }
    void failedSaveKeepsCurrentImage() {
        Env e; const auto a = e.image("a.png"), b = e.image("b.png");
        const auto unsupported = e.temp.filePath("output.unsupported");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        bool failure = false;
        DialogDriver driver([&](QWidget* d) {
            if (press(d, "saveEditedCopy")) return;
            if (auto* f = qobject_cast<QFileDialog*>(d)) {
                f->setNameFilter("All (*)");
                auto* fileName = f->findChild<QLineEdit*>("fileNameEdit");
                QVERIFY(fileName);
                fileName->setText(unsupported);
                QCOMPARE(f->selectedFiles(), QStringList{unsupported});
                QMetaObject::invokeMethod(f, "accept");
            } else if (auto* box = qobject_cast<QMessageBox*>(d)) {
                failure = true; box->accept();
            }
        });
        e.window.openImage(b);
        QVERIFY(failure); QVERIFY(!driver.expired);
        QCOMPARE(e.window.shownPathForTest(), a); QVERIFY(e.window.isWindowModified());
    }
    void successfulSaveAllowsNavigationAndLeavesSourceIntact() {
        Env e; const auto a = e.image("a.png"), b = e.image("b.png");
        const auto saved = e.temp.filePath("edited.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        DialogDriver driver([&](QWidget* d) {
            if (press(d, "saveEditedCopy")) return;
            if (auto* f = qobject_cast<QFileDialog*>(d)) {
                auto* fileName = f->findChild<QLineEdit*>("fileNameEdit");
                QVERIFY(fileName);
                // selectFile() ignores a visible dialog's focused filename edit.
                fileName->setText(saved);
                QCOMPARE(f->selectedFiles(), QStringList{saved});
                QMetaObject::invokeMethod(f, "accept");
            }
        });
        e.window.openImage(b); QVERIFY(e.ready(b)); QVERIFY(!driver.expired);
        QCOMPARE(QImage(saved).pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(QImage(a).pixelColor(0, 0), QColor(Qt::blue));
        QVERIFY(!e.window.isWindowModified());
    }
    void quickSaveBaselineFollowsUndoRedo() {
        Env e; const auto a = e.image("a.png");
        e.cfg.set("ui/general/confirmOverwrite", false);
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        QVERIFY(QMetaObject::invokeMethod(&e.window, "onQuickSaveTo", Q_ARG(QString, QStringLiteral("png"))));
        QVERIFY(!e.window.isWindowModified());
        QVERIFY(e.edit->undo()); QVERIFY(e.window.isWindowModified());
        QVERIFY(e.edit->redo()); QVERIFY(!e.window.isWindowModified());
    }
    void nestedNavigationAndEditAreRejectedDuringPrompt() {
        Env e; const auto a = e.image("a.png"), b = e.image("b.png"), c = e.image("c.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        bool rejected = false;
        DialogDriver driver([&](QWidget* d) {
            e.window.openImage(c);
            rejected = !e.edit->applyImage(tile(Qt::green), e.edit->captureSnapshot().version);
            press(d, "cancelLeaveEditedImage");
        });
        e.window.openImage(b);
        QVERIFY(rejected); QVERIFY(!driver.expired); QCOMPARE(e.window.shownPathForTest(), a);
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
    }
    void externalDeletionKeepsEditedPixels() {
        Env e; const auto a = e.image("a.png"); e.image("b.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        QVERIFY(QFile::remove(a));
        QVERIFY(QMetaObject::invokeMethod(&e.window, "onDirectoryChanged"));
        QCOMPARE(e.window.shownPathForTest(), a);
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(e.window.isWindowModified());
    }
    void discardAllowsOnlyTheRequestedNavigation() {
        Env e; const auto a = e.image("a.png"), b = e.image("b.png");
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        DialogDriver driver([](QWidget* d) { press(d, "discardEdits"); });
        e.window.openImage(b); QVERIFY(e.ready(b)); QVERIFY(!e.window.isWindowModified());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowUnsaved, MainWindowUnsavedTest)
#include "MainWindowUnsavedTest.moc"
