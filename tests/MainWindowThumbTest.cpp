// 回归：真实 MainWindow，走与 UI 相同的打开路径，确认缩略图条在“模型重置发生在
// 窗口显示之后”时仍会重排并显示缩略图（曾因 setUniformItemSizes 缓存空尺寸而塌缩）。
#include "janus/ui/MainWindow.h"

#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QAbstractItemModel>
#include <QApplication>
#include <QDragEnterEvent>
#include <QDir>
#include <QDockWidget>
#include <QDropEvent>
#include <QFile>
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

void dropLocalPath(QWidget& target, const QString& path) {
    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter(QPoint(8, 8), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&target, &enter);
    QDropEvent event(QPointF(8, 8), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&target, &event);
}

}  // namespace

class MainWindowThumbTest : public QObject {
    Q_OBJECT
private slots:
    void thumbnailStripLaysOutAndLoads();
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

    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(dock);
    auto* view = qobject_cast<QListView*>(dock->widget());
    QVERIFY(view);
    QAbstractItemModel* model = view->model();
    QVERIFY(model);

    // 打开发生在窗口显示之后：document.open -> document.opened(queued) -> onDocumentEvent -> syncThumbnails
    ctx.navigator()->setCurrent(paths.first());
    QVERIFY(ctx.document()->open(paths.first()));

    QTRY_VERIFY_WITH_TIMEOUT(model->rowCount() > 0, 3000);
    QCOMPARE(model->rowCount(), 3);

    // 回归核心：重置后 item 必须有几何（塌缩 bug 时 visualRect 为空）。
    const QModelIndex i0 = model->index(0, 0);
    QTRY_VERIFY_WITH_TIMEOUT(view->visualRect(i0).width() > 0, 2000);
    QVERIFY(view->visualRect(i0).height() > 0);

    // 缩略图能异步加载产出像素。
    QTRY_VERIFY_WITH_TIMEOUT(!model->data(i0, Qt::DecorationRole).value<QPixmap>().isNull(), 5000);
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
    QLabel* ph = canvas->findChild<QLabel*>();   // ImageView 的占位标签
    QVERIFY(ph);

    QVERIFY(ctx.document()->open(broken));
    // 解码失败后占位必须切到错误文案，而不是卡在“加载中…”
    QTRY_COMPARE_WITH_TIMEOUT(ph->text(), QStringLiteral("无法打开此图片"), 5000);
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

    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(dock);
    auto* view = qobject_cast<QListView*>(dock->widget());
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

    auto* dock = window.findChild<QDockWidget*>(QStringLiteral("thumbnailDock"));
    QVERIFY(dock);
    auto* view = qobject_cast<QListView*>(dock->widget());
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
