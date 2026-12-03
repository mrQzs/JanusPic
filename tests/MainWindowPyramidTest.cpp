#include "janus/ui/MainWindow.h"
#include <QHash>
#include <atomic>
#include "janus/uikit/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IImageSource.h"
#include "janus/core/IImagePyramid.h"
#include "janus/plugin/ServiceLocator.h"
#include "ImageView.h"
#include <QtTest>
#include <QAction>
#include <QClipboard>
#include <QFile>
#include <QDir>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QStatusBar>
#include <QTemporaryDir>

using namespace janus;
namespace {
class Config final : public base::IConfigStore {
public:
    QVariant get(const QString& key, const QVariant& fallback = {}) const override { return values.value(key, fallback); }
    void set(const QString& key, const QVariant& value) override { values.insert(key, value); }
    void remove(const QString& key) override { values.remove(key); }
    void sync() override {}
    QHash<QString, QVariant> values;
};
struct Reads { std::atomic_int full{0}, detail{0}; };
class Pyramid final : public core::IImagePyramid {
public:
    explicit Pyramid(std::shared_ptr<Reads> reads) : m_reads(std::move(reads)) {}
    QList<QSize> levelSizes() const override {
        return {{20000, 12000}, {10000, 6000}, {5000, 3000}, {2500, 1500}, {1250, 750}, {625, 375}, {313, 188}};
    }
    QImage readRegion(int level, const QRect& region, const std::atomic_bool* cancel) const override {
        const auto levels = levelSizes();
        if ((cancel && cancel->load()) || level < 0 || level >= levels.size() || region.isEmpty()
            || region.width() > 512 || region.height() > 512 || !QRect(QPoint(), levels[level]).contains(region)) return {};
        if (level == 0) ++m_reads->detail;
        QImage image(region.size(), QImage::Format_RGB32);
        image.fill(level == 0 ? Qt::red : Qt::blue);
        return image;
    }
private:
    std::shared_ptr<Reads> m_reads;
};
class Stream final : public core::IImageStream, public core::ITiledImageStream {
public:
    explicit Stream(std::shared_ptr<Reads> reads) : m_reads(std::move(reads)) {}
    QSize size() const noexcept override { return {20000, 12000}; }
    QImage readFrame(int) override { ++m_reads->full; return {}; }
    std::shared_ptr<const core::IImagePyramid> pyramid(int page) const override {
        return page == 0 ? std::make_shared<Pyramid>(m_reads) : nullptr;
    }
private:
    std::shared_ptr<Reads> m_reads;
};
class Source final : public core::IImageSource {
public:
    explicit Source(std::shared_ptr<Reads> reads) : m_reads(std::move(reads)) {}
    bool canHandle(const QByteArray&, const QString& path) const override { return path.endsWith(QStringLiteral(".pyramid-test")); }
    std::unique_ptr<core::IImageStream> open(const QString&) override { return std::make_unique<Stream>(m_reads); }
    QStringList supportedExtensions() const override { return {QStringLiteral("pyramid-test")}; }
    int priority() const override { return 1000; }
    QString name() const override { return QStringLiteral("pyramid-test"); }
private:
    std::shared_ptr<Reads> m_reads;
};
struct Env {
    QTemporaryDir temp;
    Config config;
    std::shared_ptr<Reads> reads = std::make_shared<Reads>();
    core::CoreContext context{&base::Logger::instance(), &config};
    ui::MainWindow window{&context};
    Env() {
        context.registerBuiltinImageSources();
        context.imageSources()->registerSource(std::make_shared<Source>(reads));
    }
    QString open() {
        const auto path = temp.filePath(QStringLiteral("huge.pyramid-test"));
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write("pyramid fixture") < 0) return {};
        file.close();
        window.resize(900, 650); window.show();
        window.openImage(path);
        return path;
    }
    ui::ImageView* view() { return window.findChild<ui::ImageView*>(QStringLiteral("imageCanvas")); }
};
}

class MainWindowPyramidTest final : public QObject {
    Q_OBJECT
private slots:
    void nativeGigabyteFixtureThroughMainWindow() {
        const QString directory = qEnvironmentVariable("JANUS_TIFF_SMOKE_DIR");
        if (directory.isEmpty()) QSKIP("Optional real TIFF fixture supplied by TiffPyramidTest");
        const QString path = QDir(directory).filePath(QStringLiteral("8gib-native-pyramid.tif"));
        QVERIFY(QFile::exists(path));
        const QString fontPath = QDir(qEnvironmentVariable("WINDIR")).filePath(QStringLiteral("Fonts/msyh.ttc"));
        const int fontId = QFontDatabase::addApplicationFont(fontPath);
        if (fontId >= 0) {
            QFont font; font.setFamilies(QFontDatabase::applicationFontFamilies(fontId)); font.setPointSize(9);
            QApplication::setFont(font);
        }
        Env e;
        e.window.resize(1100, 760); e.window.show();
        QElapsedTimer elapsed; elapsed.start();
        e.window.openImage(path);
        QTRY_COMPARE_WITH_TIMEOUT(e.window.shownPathForTest(), path, 10000);
        auto* view = e.view(); QVERIFY(view); QVERIFY(view->hasPyramid());
        QCOMPARE(view->imageSize(), QSize(32768, 32768));
        QVERIFY(e.context.document()->currentImage().sizeInBytes() <= 16LL * 1024 * 1024);
        view->actualSize(); view->setCenter({16384, 16384});
        view->setColorPickerMode(true);
        QSignalSpy picks(view, &ui::ImageView::colorPicked);
        QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
                          view->mapFromScene(QPointF(16384, 16384)));
        QTRY_COMPARE_WITH_TIMEOUT(picks.size(), 1, 10000);
        const auto color = picks.first()[0].value<QColor>().rgba64();
        QVERIFY(qAbs(int(color.red()) - 30000) <= 257);
        QVERIFY(qAbs(int(color.green()) - 10000) <= 257);
        QVERIFY(qAbs(int(color.blue()) - 50000) <= 257);
        QCOMPARE(picks.first()[1].toPoint(), QPoint(16384, 16384));
        qInfo() << "Native 8 GiB logical TIFF: MainWindow open + zoom + original-pixel pick" << elapsed.elapsed() << "ms";
        QTest::qWait(150);
        QVERIFY(e.window.grab().save(QDir(directory).filePath(QStringLiteral("native-pyramid-window.png"))));
    }
    void zoomUsesDetailTilesWithoutFullDecode() {
        Env e; const auto path = e.open(); QVERIFY(!path.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(e.window.shownPathForTest(), path, 8000);
        auto* view = e.view(); QVERIFY(view); QVERIFY(view->hasPyramid());
        QCOMPARE(view->imageSize(), QSize(20000, 12000));
        QVERIFY(e.window.statusBar()->currentMessage().contains(QStringLiteral("20000×12000")));
        QVERIFY(e.context.document()->currentIsDownscaled());
        view->setZoom(2.0);
        QTRY_VERIFY_WITH_TIMEOUT(e.reads->detail.load() > 0, 8000);
        QTest::qWait(550); // Past the old full-resolution debounce.
        QCOMPARE(e.reads->full.load(), 0);
        QVERIFY(e.context.document()->currentIsDownscaled());
        QVERIFY(view->hasPyramid());
        e.context.document()->close();
        QTRY_VERIFY(!view->hasPyramid());
        QVERIFY(view->imageSize().isEmpty());
    }
    void editingAndClipboardCannotLeakOverviewPixels() {
        Env e; const auto path = e.open(); QVERIFY(!path.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(e.window.shownPathForTest(), path, 8000);
        auto* view = e.view(); QVERIFY(view); QVERIFY(view->hasPyramid());
        auto* edit = e.context.services()->get<uikit::IImageEditUiService>(); QVERIFY(edit);
        QVERIFY(edit->currentImage().isNull());
        QVERIFY(!edit->captureSnapshot().isValid());
        QVERIFY(view->currentSourceImage().isNull());
        QVERIFY(view->orientedImage().isNull());
        QImage sentinel(9, 7, QImage::Format_RGB32); sentinel.fill(Qt::magenta);
        QGuiApplication::clipboard()->setImage(sentinel);
        auto* copy = e.window.findChild<QAction*>(QStringLiteral("actEditCopyImage")); QVERIFY(copy);
        copy->trigger();
        QCOMPARE(QGuiApplication::clipboard()->image(), sentinel);
        QVERIFY(view->hasPyramid());
        QCOMPARE(view->imageSize(), QSize(20000, 12000));
        QCOMPARE(e.reads->full.load(), 0); // Existing whole-image budget rejects before allocation.
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(MainWindowPyramid, MainWindowPyramidTest)
#include "MainWindowPyramidTest.moc"
