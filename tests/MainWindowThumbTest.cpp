#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/core/IDocumentSession.h"

#include <QtTest>
#include <QAbstractItemModel>
#include <QApplication>
#include <QDragEnterEvent>
#include <QDir>
#include <QDockWidget>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QLabel>
#include <QListView>
#include <QMimeData>
#include <QPixmap>
#include <QTemporaryDir>
#include <QUrl>

using namespace janus;

namespace {

QString writeImage(const QDir& dir, const QString& name, QColor color = QColor(220, 0, 200)) {
    QImage image(200, 150, QImage::Format_RGB32);
    image.fill(color);
    const QString path = dir.absoluteFilePath(name);
    if (!image.save(path, "PNG")) {
        qFatal("failed to write test image: %s", qPrintable(path));
    }
    return path;
}

QListView* thumbnailView(ui::MainWindow& window) {
    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    if (!dock) return nullptr;
    return dock->findChild<QListView*>();
}

void dropLocalPath(QWidget& target, const QString& path) {
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter(QPoint(8, 8), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&target, &enter);
    QDropEvent event(QPointF(8, 8), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&target, &event);
}

QString cannotOpenText() {
    return QString::fromUtf8(
        "\xE6\x97\xA0\xE6\xB3\x95\xE6\x89\x93\xE5\xBC\x80"
        "\xE6\xAD\xA4\xE5\x9B\xBE\xE7\x89\x87");
}

}  // namespace

class MainWindowThumbTest : public QObject {
    Q_OBJECT
private slots:
    void thumbnailStripLaysOutAndLoads();
    void thumbnailShowsFileNameAndTooltip();
    void errorClearsLoadingPlaceholder();
    void openingBrokenImageClearsPreviousThumbnails();
    void openingEmptyFolderClearsPreviousThumbnails();
};

void MainWindowThumbTest::thumbnailStripLaysOutAndLoads() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QStringList paths;
    for (int i = 0; i < 3; ++i) {
        paths << writeImage(dir, QStringLiteral("p%1.png").arg(i));
    }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWThumbTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    ctx.navigator()->setCurrent(paths.first());
    QVERIFY(ctx.document()->open(paths.first()));

    QTRY_VERIFY_WITH_TIMEOUT(model->rowCount() > 0, 3000);
    QCOMPARE(model->rowCount(), 3);

    const QModelIndex i0 = model->index(0, 0);
    QTRY_VERIFY_WITH_TIMEOUT(view->visualRect(i0).width() > 0, 2000);
    QVERIFY(view->visualRect(i0).height() > 0);
    QTRY_VERIFY_WITH_TIMEOUT(!model->data(i0, Qt::DecorationRole).value<QPixmap>().isNull(), 5000);
}

void MainWindowThumbTest::thumbnailShowsFileNameAndTooltip() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString path = writeImage(dir, QStringLiteral("very-long-file-name-with-format.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWThumbNameTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    QVERIFY(ctx.navigator()->setCurrent(path));
    QVERIFY(ctx.document()->open(path));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 1, 3000);

    const QModelIndex idx = model->index(0, 0);
    const QString fileName = QFileInfo(path).fileName();
    QCOMPARE(model->data(idx, Qt::DisplayRole).toString(), fileName);
    QCOMPARE(model->data(idx, Qt::ToolTipRole).toString(), fileName);
}

void MainWindowThumbTest::errorClearsLoadingPlaceholder() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString broken = dir.absoluteFilePath(QStringLiteral("broken.png"));
    { QFile f(broken); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("not a real png"); }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWErrTest"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(800, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QWidget* canvas = window.centralWidget();
    QVERIFY(canvas);
    QLabel* ph = canvas->findChild<QLabel*>();
    QVERIFY(ph);

    QVERIFY(ctx.document()->open(broken));
    QTRY_COMPARE_WITH_TIMEOUT(ph->text(), cannotOpenText(), 5000);
    QVERIFY(ph->isVisible());
}

void MainWindowThumbTest::openingBrokenImageClearsPreviousThumbnails() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString first = writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"));
    writeImage(dir, QStringLiteral("c.png"));
    const QString broken = dir.absoluteFilePath(QStringLiteral("broken.png"));
    { QFile f(broken); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("not a real png"); }

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWThumbBrokenClear"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    ctx.navigator()->setCurrent(first);
    QVERIFY(ctx.document()->open(first));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 4, 3000);

    QVERIFY(ctx.navigator()->setCurrent(broken));
    QVERIFY(ctx.document()->open(broken));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 0, 5000);
}

void MainWindowThumbTest::openingEmptyFolderClearsPreviousThumbnails() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    const QString first = writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"));
    writeImage(dir, QStringLiteral("c.png"));
    QVERIFY(dir.mkdir(QStringLiteral("empty")));
    const QString emptyDir = dir.absoluteFilePath(QStringLiteral("empty"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("MWThumbEmptyClear"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(1000, 700);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    auto* view = thumbnailView(window);
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    ctx.navigator()->setCurrent(first);
    QVERIFY(ctx.document()->open(first));
    QTRY_COMPARE_WITH_TIMEOUT(model->rowCount(), 3, 3000);

    dropLocalPath(window, emptyDir);
    QCOMPARE(model->rowCount(), 0);
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    MainWindowThumbTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "MainWindowThumbTest.moc"
