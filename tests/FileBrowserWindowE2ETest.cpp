#include "janus/ui/FileBrowserWindow.h"
#include "ThumbnailGridView.h"
#include "BreadcrumbBar.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QPushButton>
#include <QLineEdit>
#include <QLabel>
#include <QtTest/QtTest>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>

using janus::ui::FileBrowserWindow;
using janus::ui::ThumbnailGridView;
using janus::ui::BreadcrumbBar;

static void writePng(const QString& p, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray);
    QVERIFY2(img.save(p, "PNG"), qPrintable(p));
}

static QAction* findActionByText(QObject* root, const QString& text) {
    const auto actions = root->findChildren<QAction*>();
    for (QAction* a : actions) if (a->text() == text) return a;
    return nullptr;
}

class FileBrowserWindowE2ETest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
private slots:
    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("BrowseE2E"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
    }
    void cleanupTestCase() { delete m_ctx; delete m_cfg; }

    void activatingGridEmitsOpenImageRequested() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 3; ++i) writePng(d.filePath(QStringLiteral("e%1.png").arg(i)), 20, 20);

        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(grid);
        QTRY_VERIFY(grid->contentHeight() > 0);   // 模型就绪 + 网格已布局

        const QString target = QDir(tmp.path()).absoluteFilePath("e1.png");
        QSignalSpy spy(&window, &FileBrowserWindow::openImageRequested);
        grid->selectByPath(target);
        QCOMPARE(grid->focusPath(), target);
        grid->activateFocused();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).toString(), target);
    }

    void activatingFolderNavigatesNotOpens() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir(QStringLiteral("sub")));
        writePng(QDir(d.filePath(QStringLiteral("sub"))).filePath(QStringLiteral("inner.png")), 20, 20);
        writePng(d.filePath(QStringLiteral("top.png")), 20, 20);   // 顶层非空

        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(grid);
        auto* crumbs = window.findChild<BreadcrumbBar*>();
        QVERIFY(crumbs);
        QTRY_VERIFY(grid->contentHeight() > 0);

        const QString subPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("sub"));
        QSignalSpy spy(&window, &FileBrowserWindow::openImageRequested);
        grid->selectByPath(subPath);
        grid->activateFocused();
        // 文件夹激活:不应发 openImageRequested,而应导航进入该文件夹(面包屑路径更新)
        QCOMPARE(spy.count(), 0);
        QTRY_COMPARE(crumbs->path(), subPath);
    }

    void openInViewerActionRespectsFolders() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir(QStringLiteral("sub")));
        writePng(QDir(d.filePath(QStringLiteral("sub"))).filePath(QStringLiteral("inner.png")), 20, 20);
        writePng(d.filePath(QStringLiteral("top.png")), 20, 20);

        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(grid);
        auto* crumbs = window.findChild<BreadcrumbBar*>();
        QVERIFY(crumbs);
        QTRY_VERIFY(grid->contentHeight() > 0);

        const QString subPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("sub"));
        grid->selectByPath(subPath);   // 聚焦文件夹（经 focusEntryChanged → window 设 focusPath）
        QAction* openInViewer = findActionByText(&window, QStringLiteral("在看图中打开"));
        QVERIFY(openInViewer);
        QSignalSpy spy(&window, &FileBrowserWindow::openImageRequested);
        openInViewer->trigger();
        QCOMPARE(spy.count(), 0);                      // 文件夹不应交看图窗
        QTRY_COMPARE(crumbs->path(), subPath);         // 而应导航进入
    }

    // 设计补齐:状态栏磁盘剩余/新建文件夹钮/搜索占位随目录。
    void richChromeElements() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        writePng(QDir(tmp.path()).filePath(QStringLiteral("a.png")), 20, 20);
        FileBrowserWindow w(m_ctx);
        w.resize(1000, 700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.setDirectory(tmp.path());
        QTRY_VERIFY_WITH_TIMEOUT(
            w.findChild<QLabel*>(QStringLiteral("fbDisk")) != nullptr, 3000);
        auto* disk = w.findChild<QLabel*>(QStringLiteral("fbDisk"));
        QTRY_VERIFY_WITH_TIMEOUT(disk->text().contains(QStringLiteral("剩余")), 3000);
        QVERIFY(w.findChild<QPushButton*>(QStringLiteral("fbNewFolder")));
        auto* search = w.findChild<QLineEdit*>();
        QVERIFY(search);
        QVERIFY(search->placeholderText().contains(QStringLiteral("中搜索")));
    }
};

QTEST_MAIN(FileBrowserWindowE2ETest)
#include "FileBrowserWindowE2ETest.moc"
