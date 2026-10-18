#include "janus/ui/MainWindow.h"
#include "janus/ui/IImageEditUiService.h"
#include "janus/ui/IDocumentChangeUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IImageSource.h"
#include "janus/plugin/ServiceLocator.h"

#include <QtTest>
#include <QAction>
#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <future>

using namespace janus;
namespace {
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
    ui::IImageEditUiService* edit = ctx.services()->get<ui::IImageEditUiService>();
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
        auto* guard = e.ctx.services()->get<ui::IDocumentChangeUiService>(); QVERIFY(guard);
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
        e.window.openImage(a); QVERIFY(e.ready(a)); QVERIFY(e.modify());
        bool failure = false;
        DialogDriver driver([&](QWidget* d) {
            if (press(d, "saveEditedCopy")) return;
            if (auto* f = qobject_cast<QFileDialog*>(d)) {
                f->setNameFilter("All (*)");
                f->selectFile(e.temp.filePath("output.unsupported"));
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
                f->selectFile(saved); QMetaObject::invokeMethod(f, "accept");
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

QTEST_MAIN(MainWindowUnsavedTest)
#include "MainWindowUnsavedTest.moc"
