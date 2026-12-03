#include "janus/ui/MainWindow.h"
#include <QHash>
#include "janus/uikit/IImageEditUiService.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IImagePyramid.h"
#include "janus/plugin/ServiceLocator.h"
#include "ImageView.h"
#include "AnimFixtures.h"

#include <QtTest>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColorSpace>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QMovie>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

using namespace janus;
namespace {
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

const QColor colors[] = {Qt::red, Qt::green, Qt::blue, Qt::cyan, Qt::magenta, Qt::yellow};
QImage pattern(const QString& cells = QStringLiteral("ABCDEF"), int width = 3) {
    QImage image(width, int(cells.size()) / width, QImage::Format_RGB32);
    for (int i = 0; i < cells.size(); ++i)
        image.setPixelColor(i % width, i / width, colors[cells[i].unicode() - 'A']);
    return image;
}

struct Env {
    QTemporaryDir temp;
    Config cfg;
    core::CoreContext ctx{&base::Logger::instance(), &cfg};
    ui::MainWindow window{&ctx};
    uikit::IImageEditUiService* edit = ctx.services()->get<uikit::IImageEditUiService>();
    ui::ImageView* view = window.findChild<ui::ImageView*>(QStringLiteral("imageCanvas"));
    Env() { ctx.registerBuiltinImageSources(); }

    bool open() {
        QImage original(64, 48, QImage::Format_RGB32);
        original.fill(QColor(50, 50, 50));
        const QString path = temp.filePath(QStringLiteral("original.png"));
        if (!original.save(path)) return false;
        return openPath(path);
    }

    bool openPath(const QString& path) {
        if (path.isEmpty()) return false;
        window.resize(900, 650);
        window.show();
        window.openImage(path);
        return QTest::qWaitFor([&] {
            return window.shownPathForTest() == path
                && !ctx.navigator()->isScanning();
        }, 5000);
    }

    void presentWithoutCpuFrame(QSize size, int rotation = 0, bool flipH = false, bool flipV = false) {
        // Native pyramids already present a view without a CPU source QImage.
        // Deliberately different preview pixels detect accidental display reads;
        // the authoritative editor still owns the applied six-color edit.
        QImage preview(size, QImage::Format_RGB32);
        preview.fill(QColor(90, 90, 90));
        view->setPyramidImage(preview, core::makeMemoryPyramid(preview));
        view->setOrientation(rotation, flipH, flipV);
    }
};
}

class MainWindowOutputSourceTest final : public QObject {
    Q_OBJECT
private slots:
    void cleanup() { QGuiApplication::clipboard()->clear(); }
    void copyUsesEditedPixelsWithoutViewSource_data() {
        QTest::addColumn<int>("rotation");
        QTest::addColumn<bool>("flipH");
        QTest::addColumn<bool>("flipV");
        QTest::addColumn<QImage>("expected");
        QTest::newRow("identity") << 0 << false << false << pattern();
        QTest::newRow("clockwise") << 90 << false << false << pattern(QStringLiteral("DAEBFC"), 2);
        QTest::newRow("clockwise-flipped") << 90 << true << false << pattern(QStringLiteral("FCEBDA"), 2);
        QTest::newRow("vertical-flip") << 0 << false << true << pattern(QStringLiteral("DEFABC"));
    }
    void copyUsesEditedPixelsWithoutViewSource() {
        QFETCH(int, rotation); QFETCH(bool, flipH); QFETCH(bool, flipV); QFETCH(QImage, expected);
        Env e;
        QVERIFY(e.open()); QVERIFY(e.edit); QVERIFY(e.view);
        QVERIFY(e.edit->applyImage(pattern()));
        e.presentWithoutCpuFrame(QSize(3, 2), rotation, flipH, flipV);
        QVERIFY(e.view->currentSourceImage().isNull());
        QCOMPARE(e.ctx.document()->currentImage().size(), QSize(64, 48));
        auto* copy = e.window.findChild<QAction*>(QStringLiteral("actEditCopyImage"));
        QVERIFY(copy); QVERIFY(copy->isEnabled());
        copy->trigger();
        QCOMPARE(QGuiApplication::clipboard()->image().convertToFormat(QImage::Format_RGB32), expected);
        QCOMPARE(e.edit->currentImage(), pattern()); // output orientation does not edit the document
    }
    void copyIgnoresStaleNonEmptyViewPixels() {
        Env e;
        QVERIFY(e.open()); QVERIFY(e.edit); QVERIFY(e.view);
        QVERIFY(e.edit->applyImage(pattern()));
        QImage stale(3, 2, QImage::Format_RGB32);
        stale.fill(Qt::gray);
        e.view->setImage(stale);
        e.view->setOrientation(90, true, false);
        QVERIFY(!e.view->currentSourceImage().isNull());
        auto* copy = e.window.findChild<QAction*>(QStringLiteral("actEditCopyImage"));
        QVERIFY(copy); QVERIFY(copy->isEnabled());
        copy->trigger();
        QCOMPARE(QGuiApplication::clipboard()->image().convertToFormat(QImage::Format_RGB32),
                 pattern(QStringLiteral("FCEBDA"), 2));
    }
    void orientedOutputPreservesDeepPixelsAndColorSpace() {
        Env e;
        QVERIFY(e.open()); QVERIFY(e.edit); QVERIFY(e.view);
        QImage edited(3, 2, QImage::Format_RGBA64);
        edited.fill(QColor::fromRgba64(12345, 23456, 34567, 45678));
        const QColor corner = QColor::fromRgba64(11111, 22222, 33333, 44444);
        edited.setPixelColor(0, 1, corner);
        edited.setColorSpace(QColorSpace(QColorSpace::DisplayP3));
        QVERIFY(e.edit->applyImage(edited));
        e.presentWithoutCpuFrame(edited.size(), 90);
        const auto full = e.window.ensureFullOrientedCurrentImage();
        QVERIFY(full.fullAvailable);
        QCOMPARE(full.image.size(), QSize(2, 3));
        QCOMPARE(full.image.format(), QImage::Format_RGBA64);
        QCOMPARE(full.image.pixelColor(0, 0).rgba64(), corner.rgba64());
        QCOMPARE(full.image.pixelColor(1, 0).rgba64(), edited.pixelColor(0, 0).rgba64());
        QCOMPARE(full.image.colorSpace(), edited.colorSpace());
        QCOMPARE(e.edit->currentImage(), edited);
    }
    void copyUsesCurrentAnimationFrameWithoutPausing() {
        Env e;
        QVERIFY(e.openPath(animfx::writeAnimGif(QDir(e.temp.path()))));
        QTRY_VERIFY(e.window.findChild<QMovie*>());
        auto* movie = e.window.findChild<QMovie*>();
        QTRY_COMPARE(movie->state(), QMovie::Running);
        QVERIFY(movie->jumpToFrame(1)); // second frame is black; disk first frame is white
        QCOMPARE(movie->currentImage().pixelColor(0, 0), QColor(Qt::black));
        auto* copy = e.window.findChild<QAction*>(QStringLiteral("actEditCopyImage"));
        QVERIFY(copy); QVERIFY(copy->isEnabled());
        copy->trigger();
        const auto image = QGuiApplication::clipboard()->image();
        QCOMPARE(image.size(), QSize(1, 1));
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(movie->state(), QMovie::Running);
    }
    void wallpaperUsesEditedOrientedSource() {
        Env e;
        QVERIFY(e.open()); QVERIFY(e.edit); QVERIFY(e.view);
        QVERIFY(e.edit->applyImage(pattern()));
        e.presentWithoutCpuFrame(QSize(3, 2), 90);
        e.cfg.set(QStringLiteral("ui/wallpaper/dryRun"), true);
        const QDir wallpaper(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                             + QStringLiteral("/wallpaper"));
        const auto cleanupFiles = qScopeGuard([&] {
            for (const auto& name : wallpaper.entryList({QStringLiteral("wallpaper_*.png")}, QDir::Files))
                QFile::remove(wallpaper.filePath(name));
        });
        auto* action = e.window.findChild<QAction*>(QStringLiteral("actFileWallpaperCenter"));
        QVERIFY(action); QVERIFY(action->isEnabled());
        action->trigger();
        const auto files = wallpaper.entryList({QStringLiteral("wallpaper_*.png")}, QDir::Files);
        QCOMPARE(files.size(), 1);
        QCOMPARE(QImage(wallpaper.filePath(files.first())).convertToFormat(QImage::Format_RGB32),
                 pattern(QStringLiteral("DAEBFC"), 2));
    }
    void printPreviewUsesEditedOrientedSource() {
        Env e;
        QVERIFY(e.open()); QVERIFY(e.edit); QVERIFY(e.view);
        QVERIFY(e.edit->applyImage(pattern().scaled(96, 64, Qt::IgnoreAspectRatio,
                                                   Qt::FastTransformation)));
        e.presentWithoutCpuFrame(QSize(96, 64), 90);
        QImage rendered;
        bool dialogFound = false;
        bool timedOut = false;
        QTimer watchdog;
        watchdog.setSingleShot(true);
        connect(&watchdog, &QTimer::timeout, &e.window, [&] {
            timedOut = true;
            for (auto* dialog : e.window.findChildren<QDialog*>())
                if (dialog->isVisible()) dialog->reject();
        });
        QTimer inspect;
        inspect.setInterval(20);
        connect(&inspect, &QTimer::timeout, &e.window, [&] {
            auto* dialog = e.window.findChild<QDialog*>(QStringLiteral("printPreviewDialog"));
            if (!dialog) return;
            dialogFound = true;
            if (auto* rotate = dialog->findChild<QCheckBox*>(QStringLiteral("printRotateToFit")))
                rotate->setChecked(false);
            if (auto* sheet = dialog->findChild<QWidget*>(QStringLiteral("printSheet")))
                rendered = sheet->grab().toImage().convertToFormat(QImage::Format_RGB32);
            inspect.stop();
            dialog->reject();
        });
        inspect.start();
        watchdog.start(5000);
        QVERIFY(QMetaObject::invokeMethod(&e.window, "onPrint", Qt::DirectConnection));
        watchdog.stop();
        inspect.stop();
        QVERIFY2(!timedOut, "Print preview did not become inspectable within 5 seconds");
        QVERIFY(dialogFound); QVERIFY(!rendered.isNull());
        // Read actual preview pixels. Locate the six-color image on the page,
        // then check interior cell centers against an independent orientation golden.
        QRect imageBounds;
        for (int y = 0; y < rendered.height(); ++y)
            for (int x = 0; x < rendered.width(); ++x)
                for (const QColor& color : colors)
                    if (rendered.pixelColor(x, y) == color)
                        imageBounds |= QRect(x, y, 1, 1);
        QVERIFY(!imageBounds.isEmpty());
        const QImage expected = pattern(QStringLiteral("DAEBFC"), 2);
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 2; ++x) {
                const QPoint sample(imageBounds.left() + (2 * x + 1) * imageBounds.width() / 4,
                                    imageBounds.top() + (2 * y + 1) * imageBounds.height() / 6);
                QCOMPARE(rendered.pixelColor(sample), expected.pixelColor(x, y));
            }
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(MainWindowOutputSource) {
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("JanusPicOutputSourceTest-%1")
                                        .arg(QCoreApplication::applicationPid()));
    QStandardPaths::setTestModeEnabled(true);
    MainWindowOutputSourceTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "MainWindowOutputSourceTest.moc"
