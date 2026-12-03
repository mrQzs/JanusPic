#include "janus/ui/MainWindow.h"
#include <QHash>
#include "janus/uikit/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/plugin/EventBus.h"
#include "AnimFixtures.h"

#include <QtTest>
#include <QFile>
#include <QMovie>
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
    explicit Pages(bool broken) : m_broken(broken) {}
    QSize size() const noexcept override { return {64, 48}; }
    int frameCount() const noexcept override { return 2; }
    QImage readFrame(int page) override {
        if (page == 1) {
            QThread::msleep(60); // deterministic pending window, worker only
            if (m_broken) return {};
        }
        return tile(page == 0 ? Qt::blue : Qt::green);
    }
private:
    bool m_broken;
};
class PageSource final : public core::IImageSource {
public:
    bool canHandle(const QByteArray&, const QString& path) const override {
        return path.endsWith(QStringLiteral(".pages"));
    }
    std::unique_ptr<core::IImageStream> open(const QString& path) override {
        return std::make_unique<Pages>(path.contains(QStringLiteral("broken")));
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("pages")}; }
    int priority() const override { return 1000; }
    QString name() const override { return QStringLiteral("editor-paging-test"); }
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
    QString image(const QString& name, Qt::GlobalColor color = Qt::blue) {
        const auto path = temp.filePath(name);
        if (!tile(color).save(path, "PNG")) qFatal("Could not write editor fixture");
        return path;
    }
    bool ready(const QString& path, int page = 0) {
        return QTest::qWaitFor([&] {
            const auto snapshot = edit->captureSnapshot();
            return snapshot.isValid() && snapshot.path == path && snapshot.page == page;
        }, 5000);
    }
};
}

class MainWindowEditorSessionTest final : public QObject {
    Q_OBJECT
private slots:
    void samePathCacheHitRejectsBeforeQueuedOpened() {
        Env e; const auto a = e.image(QStringLiteral("a.png"));
        e.window.openImage(a); QVERIFY(e.ready(a));
        const auto before = e.edit->captureSnapshot();
        QVERIFY(e.edit->applyImage(tile(Qt::red), before.version));
        const auto edited = e.edit->captureSnapshot();
        e.ctx.document()->open(a); // synchronous cache hit, UI still shows edited a
        QVERIFY(e.edit->currentImage().isNull());
        QVERIFY(!e.edit->applyImage(tile(Qt::yellow), edited.version));
        QVERIFY(!e.edit->applyImage(tile(Qt::yellow))); // compatibility gate too
        QVERIFY(!e.edit->undo());
        QVERIFY(e.ready(a));
        QCOMPARE(e.edit->currentImage().cacheKey(), before.image.cacheKey());
        QVERIFY(!e.edit->isCurrent(before.version));
        QVERIFY(!e.edit->undo());
    }
    void queuedCloseAndAbaNavigationCannotResurrectHistory() {
        Env e; const auto a = e.image(QStringLiteral("a.png"));
        const auto b = e.image(QStringLiteral("b.png"), Qt::green);
        e.window.openImage(a); QVERIFY(e.ready(a));
        const auto old = e.edit->captureSnapshot();
        e.ctx.document()->close();
        e.ctx.document()->open(b);
        e.ctx.document()->open(a);
        QVERIFY(!e.edit->applyImage(tile(Qt::red), old.version));
        QVERIFY(e.ready(a));
        QCOMPARE(e.window.shownPathForTest(), a);
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::blue));
        QVERIFY(!e.edit->isCurrent(old.version));
    }
    void undoToSameQImageStillRejectsOldDialog() {
        Env e; const auto a = e.image(QStringLiteral("a.png"));
        e.window.openImage(a); QVERIFY(e.ready(a));
        const auto old = e.edit->captureSnapshot();
        QVERIFY(e.edit->applyImage(tile(Qt::red), old.version));
        QVERIFY(e.edit->undo());
        QCOMPARE(e.edit->currentImage().cacheKey(), old.image.cacheKey());
        QVERIFY(!e.edit->applyImage(tile(Qt::yellow), old.version));
        QVERIFY(e.edit->redo());
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
    }
    void onlyOneQueuedResultCanCommit() {
        Env e; const auto a = e.image(QStringLiteral("a.png"));
        e.window.openImage(a); QVERIFY(e.ready(a));
        const auto version = e.edit->captureSnapshot().version;
        int finished = 0, accepted = 0;
        for (auto color : {Qt::red, Qt::green})
            QTimer::singleShot(0, &e.window, [&, version, color] {
                accepted += e.edit->applyImage(tile(color), version);
                ++finished;
            });
        QTRY_COMPARE(finished, 2);
        QCOMPARE(accepted, 1);
        QVERIFY(e.edit->undo());
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::blue));
        QVERIFY(!e.edit->undo());
    }
    void pendingPageRejectsEvenBeforeLoadingEvent() {
        Env e; const auto a = e.image(QStringLiteral("book.pages"));
        e.window.openImage(a); QVERIFY(e.ready(a));
        QCOMPARE(e.ctx.document()->pageCount(), 2);
        const auto old = e.edit->captureSnapshot();
        e.ctx.document()->setCurrentPage(1);
        QCOMPARE(e.ctx.document()->currentPage(), 0);
        QVERIFY(!e.edit->captureSnapshot().isValid());
        QVERIFY(!e.edit->applyImage(tile(Qt::red), old.version));
        QVERIFY(e.ready(a, 1));
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::green));
        QVERIFY(!e.edit->isCurrent(old.version));
    }
    void failedPageKeepsEditedPixelsAndInvalidatesTicket() {
        Env e; const auto a = e.image(QStringLiteral("broken.pages"));
        e.window.openImage(a); QVERIFY(e.ready(a));
        QVERIFY(e.edit->applyImage(tile(Qt::red), e.edit->captureSnapshot().version));
        const auto old = e.edit->captureSnapshot();
        e.ctx.document()->setCurrentPage(1);
        QVERIFY(e.ready(a));
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
        QVERIFY(!e.edit->isCurrent(old.version));
        QVERIFY(e.edit->applyImage(tile(Qt::yellow), e.edit->captureSnapshot().version));
        QVERIFY(e.edit->undo());
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
    }
    void wrongThreadCannotReadOrCommitEditor() {
        Env e; const auto a = e.image(QStringLiteral("a.png"));
        e.window.openImage(a); QVERIFY(e.ready(a));
        const auto version = e.edit->captureSnapshot().version;
        auto result = std::async(std::launch::async, [edit = e.edit, version] {
            return !edit->captureSnapshot().isValid() && edit->currentImage().isNull()
                && !edit->applyImage(tile(Qt::red), version) && !edit->undo();
        });
        QVERIFY(result.get());
        QVERIFY(e.edit->isCurrent(version));
    }
    void editingSnapshotPausesAnimationButReadDoesNot() {
        Env e;
        e.window.openImage(animfx::writeAnimGif(QDir(e.temp.path())));
        QTRY_VERIFY(e.window.findChild<QMovie*>());
        auto* movie = e.window.findChild<QMovie*>();
        QTRY_COMPARE(movie->state(), QMovie::Running);
        QVERIFY(!e.edit->currentImage().isNull());
        QCOMPARE(movie->state(), QMovie::Running);
        const auto snapshot = e.edit->captureSnapshot();
        QVERIFY(snapshot.isValid());
        QCOMPARE(movie->state(), QMovie::Paused);
        QVERIFY(movie->jumpToFrame((movie->currentFrameNumber() + 1) % 2));
        QVERIFY(!e.edit->isCurrent(snapshot.version));
    }
    void replacingAnimationRejectsReentrantEdits() {
        Env e;
        e.window.openImage(animfx::writeAnimGif(QDir(e.temp.path())));
        QTRY_VERIFY(e.window.findChild<QMovie*>());
        auto* movie = e.window.findChild<QMovie*>();
        const auto snapshot = e.edit->captureSnapshot();
        QVERIFY(snapshot.isValid());
        bool reentered = false;
        bool captured = false;
        bool applied = false;
        QObject::connect(movie, &QObject::destroyed, &e.window, [&] {
            reentered = true;
            const auto nested = e.edit->captureSnapshot();
            captured = nested.isValid();
            applied = e.edit->applyImage(tile(Qt::yellow), nested.version);
        });
        QVERIFY(e.edit->applyImage(tile(Qt::red), snapshot.version));
        QVERIFY(reentered);
        QVERIFY(!captured);
        QVERIFY(!applied);
        QCOMPARE(e.edit->currentImage().pixelColor(0, 0), QColor(Qt::red));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowEditorSession, MainWindowEditorSessionTest)
#include "MainWindowEditorSessionTest.moc"
