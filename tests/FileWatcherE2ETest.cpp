// 端到端：真实 MainWindow + 临时目录 + QFileSystemWatcher。
// MainWindow 在 document.opened 事件里建立 watcher；后续目录里的增删通过 watcher → 200ms
// 防抖 → onDirectoryChanged → navigator->refresh() → UI 同步。这条链涉及文件系统事件 +
// 异步打开 + Qt timer，因此统一用 QTRY_VERIFY_WITH_TIMEOUT 等待最终态。

#include "janus/ui/MainWindow.h"

#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/core/IDirectoryNavigator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QTemporaryDir>

using namespace janus;

namespace {
QString writeImage(const QDir& dir, const QString& name, int w = 80, int h = 60,
                   QColor c = QColor(64, 128, 192)) {
    QImage im(w, h, QImage::Format_RGB32);
    im.fill(c);
    const QString p = dir.absoluteFilePath(name);
    if (!im.save(p, "PNG")) {
        qFatal("failed to write test image: %s", qPrintable(p));
    }
    return p;
}

// 等到主图打开完成（document.opened 异步事件已被消费）后 watcher 才挂上目录。
// 通过等 currentPath() 落到目标值来等到这一刻。
void openInWindow(core::CoreContext& ctx, ui::MainWindow& window, const QString& path) {
    QVERIFY(ctx.navigator()->setCurrent(path));
    QVERIFY(ctx.document()->open(path));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.document()->currentPath(), path, 5000);
    QTest::qWait(50);   // 让 onDocumentEvent 排队的 watchCurrentDir 跑完
    Q_UNUSED(window);
}
}  // namespace

class FileWatcherE2ETest : public QObject {
    Q_OBJECT
private slots:
    void addingFileShowsInNavigator();
    void deletingNonCurrentRemovesFromNavigator();
    void deletingCurrentJumpsToNeighbor();
    void deletingAllShowsEmptyState();
};

void FileWatcherE2ETest::addingFileShowsInNavigator() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"));
    writeImage(dir, QStringLiteral("c.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("WatchAdd"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.resize(800, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    openInWindow(ctx, window, dir.absoluteFilePath(QStringLiteral("a.png")));
    QCOMPARE(ctx.navigator()->count(), 3);

    // 外部新增文件 → watcher 触发 → 防抖 200ms → onDirectoryChanged → navigator 应升到 4
    writeImage(dir, QStringLiteral("d.png"));
    QTRY_COMPARE_WITH_TIMEOUT(ctx.navigator()->count(), 4, 5000);

    QStringList names;
    for (const QString& p : ctx.navigator()->entries()) names << QFileInfo(p).fileName();
    QCOMPARE(names, (QStringList{QStringLiteral("a.png"), QStringLiteral("b.png"),
                                 QStringLiteral("c.png"), QStringLiteral("d.png")}));
}

void FileWatcherE2ETest::deletingNonCurrentRemovesFromNavigator() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"));
    writeImage(dir, QStringLiteral("c.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("WatchDelOther"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const QString aPath = dir.absoluteFilePath(QStringLiteral("a.png"));
    openInWindow(ctx, window, aPath);

    // 删 b.png（非当前）→ 当前应保持 a，count 收到 2
    const QString removedPath = dir.absoluteFilePath(QStringLiteral("b.png"));
    QVERIFY(QFile::remove(removedPath));
    // Windows directory notifications can arrive before the provider's
    // directory enumeration reflects the completed delete. Wait for the
    // filesystem truth before asserting the debounced watcher refresh.
    QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(removedPath), 1000);
    QTRY_COMPARE_WITH_TIMEOUT(ctx.navigator()->count(), 2, 5000);
    QCOMPARE(ctx.navigator()->currentPath(), aPath);
}

void FileWatcherE2ETest::deletingCurrentJumpsToNeighbor() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("a.png"));
    writeImage(dir, QStringLiteral("b.png"));
    writeImage(dir, QStringLiteral("c.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("WatchDelCurrent"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    const QString bPath = dir.absoluteFilePath(QStringLiteral("b.png"));
    openInWindow(ctx, window, bPath);

    // 删当前 b → refresh false → openCurrent(c) → currentPath 落到 c
    QVERIFY(QFile::remove(bPath));
    QTRY_VERIFY_WITH_TIMEOUT(
        QFileInfo(ctx.navigator()->currentPath()).fileName() == QStringLiteral("c.png"), 5000);
    QCOMPARE(ctx.navigator()->count(), 2);
}

void FileWatcherE2ETest::deletingAllShowsEmptyState() {
    QTemporaryDir tmp; QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    writeImage(dir, QStringLiteral("only.png"));

    base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("WatchEmpty"));
    core::CoreContext ctx(&base::Logger::instance(), &cfg);
    ctx.registerBuiltinImageSources();

    ui::MainWindow window(&ctx);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    openInWindow(ctx, window, dir.absoluteFilePath(QStringLiteral("only.png")));
    QVERIFY(QFile::remove(dir.absoluteFilePath(QStringLiteral("only.png"))));

    // 全删 → onDirectoryChanged 应 close document、清画布、count 归零
    QTRY_COMPARE_WITH_TIMEOUT(ctx.navigator()->count(), 0, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!ctx.document()->isOpen(), 5000);
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    FileWatcherE2ETest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "FileWatcherE2ETest.moc"
