#include "janus/ui/FileBrowserWindow.h"
#include "janus/uikit/IDocumentChangeUiService.h"
#include "ArchiveModeBar.h"
#include "ArchiveTreePanel.h"
#include "BrowseModel.h"
#include "BrowseDetailsView.h"
#include "ThumbnailGridView.h"
#include "ThumbnailLoader.h"
#include "BreadcrumbBar.h"
#include "VideoThumbQueue.h"   // F27 片5:焦点兜底请求观测

#ifdef JANUS_TEST_HAS_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"   // topics::kSlideshowRequested
#include "janus/plugin/EventBus.h"
#include "janus/plugin/IFavoritesService.h"
#include "janus/plugin/ServiceLocator.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QBuffer>
#include <QComboBox>
#include <QPushButton>
#include <QIcon>
#include <QLineEdit>
#include <QToolButton>
#include <QRegularExpression>
#include <QLabel>
#include <QMessageBox>
#include <QDialog>
#include <QTimer>
#include <QTreeView>
#include <QtTest/QtTest>
#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QImage>
#include <QInputDialog>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QScopeGuard>

#include <functional>

using janus::ui::BrowseModel;
using janus::ui::BrowseDetailsView;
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

static void acceptNextDirectoryDialog(const QString& dir) {
    QTimer::singleShot(0, [dir] {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if (!dialog) qFatal("expected QFileDialog");
        dialog->setDirectory(dir);
        dialog->selectFile(dir);
        static_cast<QDialog*>(dialog)->accept();
    });
}

// B2-11:删除先弹确认对话框(永久删除一律确认)。在嵌套事件循环里找到它并按键;
// 没弹出也不常驻(10 秒兜底自毁)。
static void answerDeleteConfirm(bool accept) {
    auto* poll = new QTimer(qApp);
    poll->setInterval(10);
    QObject::connect(poll, &QTimer::timeout, poll, [poll, accept] {
        QWidget* dialog = QApplication::activeModalWidget();
        if (!dialog || dialog->objectName() != QLatin1String("fileDeleteDialog")) return;
        if (auto* button = dialog->findChild<QPushButton*>(
                accept ? QStringLiteral("confirmAccept") : QStringLiteral("confirmCancel")))
            button->click();
        poll->deleteLater();
    });
    poll->start();
    QTimer::singleShot(10000, poll, &QObject::deleteLater);
}

// B2-11 品牌重命名框:主干输入框填新名(连本扩展名一起填也行)并按「重命名」。
static void acceptNextRenameDialog(const QString& name) {
    QTimer::singleShot(0, [name] {
        QWidget* dialog = QApplication::activeModalWidget();
        if (!dialog || dialog->objectName() != QLatin1String("fbRenameDialog"))
            qFatal("expected fbRenameDialog");
        auto* stem = dialog->findChild<QLineEdit*>(QStringLiteral("renameStem"));
        auto* accept = dialog->findChild<QPushButton*>(QStringLiteral("renameAccept"));
        if (!stem || !accept) qFatal("rename dialog parts missing");
        stem->setText(name);
        accept->click();
    });
}

namespace {
class DocumentChangeProbe final : public janus::uikit::IDocumentChangeUiService {
public:
    int calls = 0;
    std::function<bool()> confirm = [] { return false; };
    bool confirmDocumentChange() override { ++calls; return confirm(); }
};
}  // namespace

#ifdef JANUS_TEST_HAS_LIBARCHIVE
// F21 片4:归档链 E2E 的 zip fixture(真 PNG 字节,先例 ArchiveMainWindowE2E)。
static QByteArray pngBytes(const QColor& c) {
    QImage im(16, 16, QImage::Format_RGB32);
    im.fill(c);
    QByteArray out;
    QBuffer buf(&out);
    buf.open(QIODevice::WriteOnly);
    im.save(&buf, "PNG");
    return out;
}

static bool writeZipFx(const QString& zipPath,
                       const QVector<QPair<QByteArray, QByteArray>>& items) {
    struct archive* a = archive_write_new();
    if (!a) return false;
    bool ok = archive_write_set_format_zip(a) == ARCHIVE_OK;
#ifdef Q_OS_WIN
    ok = ok && archive_write_open_filename_w(a, reinterpret_cast<const wchar_t*>(zipPath.utf16())) == ARCHIVE_OK;
#else
    const QByteArray encodedZipPath = QFile::encodeName(zipPath);
    ok = ok && archive_write_open_filename(a, encodedZipPath.constData()) == ARCHIVE_OK;
#endif
    for (const auto& it : items) {
        if (!ok) break;
        struct archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, it.first.constData());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_entry_set_size(e, it.second.size());
        ok = ok && archive_write_header(a, e) == ARCHIVE_OK;
        if (ok && !it.second.isEmpty())
            ok = ok && archive_write_data(a, it.second.constData(), it.second.size())
                          == static_cast<la_ssize_t>(it.second.size());
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
    return ok;
}
#endif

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

    void closeReleasesThumbnailsInPersistentBrowserAndReopens() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const auto path = QDir(directory.path()).filePath("release.png");
        writePng(path, 256, 192);
        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(directory.path());
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(grid);
        auto* model = window.findChild<BrowseModel*>();
        QVERIFY(model);
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);
        grid->selectByPath(path);
        QVERIFY(!window.findChild<QLabel*>("infoPreview"));
        QCOMPARE(grid->cachedThumbnailCountForTest(), 0);
        window.show();
        QTRY_VERIFY(grid->cachedThumbnailCountForTest() > 0);
        grid->selectByPath(path);
        QPointer<QLabel> preview = window.findChild<QLabel*>("infoPreview");
        QVERIFY(preview);
        QVERIFY(!preview->pixmap().isNull());
        window.close();
        QVERIFY(!window.isVisible());
        QCOMPARE(grid->cachedThumbnailCountForTest(), 0);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(preview.isNull());
        const auto loaders = window.findChildren<janus::ui::ThumbnailLoader*>();
        QVERIFY(!loaders.isEmpty());
        for (auto* loader : loaders) {
            QTRY_VERIFY(!loader->busy());
            const auto state = loader->workState();
            QCOMPARE(state.pendingDeliveryBytes, 0);
            QCOMPARE(state.workingImageBytes, 0);
        }
        window.show();
        QTRY_VERIFY(grid->cachedThumbnailCountForTest() > 0);
        preview = window.findChild<QLabel*>("infoPreview");
        QVERIFY(preview);
        QVERIFY(!preview->pixmap().isNull());
    }

    // S-BROWSE 片2:browsebar 本地 QSS 段在位(工具栏/面包屑凹槽/段药丸/
    // 搜索框)——rebuildStyleSheet 整串覆盖式,段丢失即视觉回退。
    void browsebarStyleSegmentsPresent() {
        FileBrowserWindow window(m_ctx);
        const QString qss = window.styleSheet();
        QVERIFY(qss.contains(QStringLiteral("#fbCrumbs")));
        QVERIFY(qss.contains(QStringLiteral("janusCrumbSeg")));
        QVERIFY(qss.contains(QStringLiteral("janusCrumbCur")));
        QVERIFY(qss.contains(QStringLiteral("QLineEdit#fbSearch")));
        QVERIFY(qss.contains(
            QStringLiteral("QToolBar#fbToolbar > QToolButton:checked")));
        QVERIFY(window.findChild<QLineEdit*>(QStringLiteral("fbSearch")));
        // 复核修正(高)钉子:checked 背景须带 alpha(#AARRGGBB 9 位),
        // 且与前景色不同——半透明令牌 .name() 丢 alpha 曾致暗色同色不可见。
        static const QRegularExpression re(QStringLiteral(
            "QToolButton:checked \\{\\s*background:(#[0-9a-fA-F]+); color:(#[0-9a-fA-F]+)"));
        const auto m = re.match(qss);
        QVERIFY2(m.hasMatch(), qPrintable(qss.right(400)));
        QCOMPARE(m.captured(1).size(), 9);            // HexArgb
        QVERIFY(m.captured(1).mid(3) != m.captured(2).mid(1));   // 底≠字
        // 片4:详情视图行/表头段在位。
        QVERIFY(qss.contains(
            QStringLiteral("BrowseDetailsView QTreeView::item:selected")));
        QVERIFY(qss.contains(
            QStringLiteral("BrowseDetailsView QHeaderView::section")));
        // 片5:树节点药丸段在位。
        QVERIFY(qss.contains(
            QStringLiteral("FolderTreePanel QTreeView::item:selected")));
    }

    // S-BROWSE 片6:整窗视觉快照(JANUS_SNAP_DIR 门控,人工目检)——
    // 网格态与详情态各一张,覆盖 browsebar/面包屑/树/网格单元/详情行。
    void browseWindowSnapshot() {
        const QByteArray snap = qgetenv("JANUS_SNAP_DIR");
        if (snap.isEmpty()) QSKIP("设 JANUS_SNAP_DIR 输出快照");
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir(QStringLiteral("album")));
        writePng(QDir(d.filePath(QStringLiteral("album")))
                     .filePath(QStringLiteral("in.png")), 40, 30);
        for (int i = 0; i < 4; ++i)
            writePng(d.filePath(QStringLiteral("s%1.png").arg(i)), 64, 48);

        FileBrowserWindow window(m_ctx);
        window.resize(1280, 800);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(grid);
        QTRY_VERIFY(grid->contentHeight() > 0);
        // 终轮复核低5:条件等待替代定长 400ms——4 图缩略齐备再抓,
        // 高负载下不再抓到占位灰块。
        QTRY_VERIFY_WITH_TIMEOUT(grid->cachedThumbnailCountForTest() >= 4,
                                 8000);
        // 终轮复核中3:目录先建、save 必验——目录缺失/不可写时快照
        // 静默丢失曾照样绿。
        const QString snapDir = QString::fromLocal8Bit(snap);
        QVERIFY2(QDir().mkpath(snapDir), qPrintable(snapDir));
        QVERIFY(window.grab().save(snapDir
                                   + QStringLiteral("/s_browse_grid.png")));
        QAction* det = findActionByText(&window, QStringLiteral("详情视图"));
        QVERIFY(det);
        det->trigger();
        // 详情缩略列全部回填(4 图片行 icon 非空)再抓。
        auto* details = window.findChild<janus::ui::BrowseDetailsView*>();
        QVERIFY(details);
        auto* dtree = details->findChild<QTreeView*>();
        QVERIFY(dtree);
        const auto detailThumbsFilled = [dtree]() {
            auto* m = dtree->model();
            int filled = 0;
            for (int g = 0; g < m->rowCount(); ++g) {
                const QModelIndex group = m->index(g, 0);
                for (int r = 0; r < m->rowCount(group); ++r) {
                    const QModelIndex nameIdx = m->index(r, 1, group);
                    if (m->data(nameIdx, Qt::UserRole).toString()
                            .endsWith(QStringLiteral(".png"))
                        && !m->data(m->index(r, 0, group), Qt::DecorationRole)
                                .value<QIcon>().isNull())
                        ++filled;
                }
            }
            return filled;
        };
        QTRY_VERIFY_WITH_TIMEOUT(detailThumbsFilled() >= 4, 8000);
        QVERIFY(window.grab().save(snapDir
                                   + QStringLiteral("/s_browse_details.png")));
    }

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

    // 片7:后退/前进历史——两次导航后可后退,后退到位可前进,
    // 新导航清前进分支;action 启停随栈状态。
    void backForwardNavigatesHistory() {
        QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
        QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
        writePng(QDir(tmpA.path()).filePath(QStringLiteral("a.png")), 20, 20);
        writePng(QDir(tmpB.path()).filePath(QStringLiteral("b.png")), 20, 20);

        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        QAction* back = nullptr;
        QAction* fwd  = nullptr;
        for (QAction* a : window.findChildren<QAction*>()) {
            if (a->text() == QStringLiteral("后退")) back = a;
            if (a->text() == QStringLiteral("前进")) fwd  = a;
        }
        QVERIFY(back && fwd);
        QVERIFY(!back->isEnabled());
        QVERIFY(!fwd->isEnabled());

        auto* model = window.findChild<BrowseModel*>();
        QVERIFY(model);   // 失败即刻定位,不落到空串目录比较
        const auto curDir = [model]() {
            return QDir(model->currentDir()).absolutePath();
        };
        window.setDirectory(tmpA.path());
        window.setDirectory(tmpB.path());
        QVERIFY(back->isEnabled());
        QVERIFY(!fwd->isEnabled());

        back->trigger();                       // B → A(断言真实目录)
        QCOMPARE(curDir(), QDir(tmpA.path()).absolutePath());
        QVERIFY(fwd->isEnabled());
        fwd->trigger();                        // A → B
        QCOMPARE(curDir(), QDir(tmpB.path()).absolutePath());
        QVERIFY(back->isEnabled());
        QVERIFY(!fwd->isEnabled());

        back->trigger();                       // 回 A
        QTemporaryDir tmpC; QVERIFY(tmpC.isValid());   // 私有目录,不依赖宿主 temp
        writePng(QDir(tmpC.path()).filePath(QStringLiteral("c.png")), 20, 20);
        window.setDirectory(tmpC.path());      // 新导航:前进分支失效
        QCOMPARE(curDir(), QDir(tmpC.path()).absolutePath());
        QVERIFY(!fwd->isEnabled());
        QVERIFY(back->isEnabled());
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

    // B2 放映选中:角落快捷只发布跨网格/详情共享的图片选择集。
    void slideshowSelectedPublishesEvent() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir(QStringLiteral("sub")));   // 文件夹不得进放映列表
        QStringList imgs;
        for (int i = 0; i < 3; ++i) {
            const QString p = d.filePath(QStringLiteral("s%1.png").arg(i));
            writePng(p, 20, 20);
            imgs << p;
        }

        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(grid);
        QTRY_VERIFY(grid->contentHeight() > 0);

        QStringList gotPaths;
        int gotStart = -1, calls = 0;
        m_ctx->eventBus()->subscribe(
            QString::fromUtf8(janus::core::topics::kSlideshowRequested),
            [&](const QVariantMap& payload) {
                ++calls;
                gotPaths = payload.value(QStringLiteral("paths")).toStringList();
                gotStart = payload.value(QStringLiteral("startIndex")).toInt();
            });

        grid->selectPaths({imgs.at(0), imgs.at(2)}, imgs.at(2));
        QAction* act = findActionByText(&window, QStringLiteral("放映选中"));
        QVERIFY(act);
        act->trigger();
        QCOMPARE(calls, 1);
        QCOMPARE(gotPaths.size(), 2);
        QVERIFY(gotPaths.contains(imgs.at(0)));
        QVERIFY(gotPaths.contains(imgs.at(2)));
        QVERIFY(!gotPaths.contains(d.filePath(QStringLiteral("sub"))));
        QCOMPARE(gotStart, gotPaths.indexOf(imgs.at(2)));
    }

    // A5 浏览器删除:fbDelete 永久删焦点文件 → 重扫后网格少一项;
    // 焦点为文件夹时不动作。
    void deleteRemovesFocusedFileOnly() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir(QStringLiteral("sub")));
        const QString f0 = d.filePath(QStringLiteral("d0.png"));
        const QString f1 = d.filePath(QStringLiteral("d1.png"));
        writePng(f0, 20, 20);
        writePng(f1, 20, 20);
        m_cfg->set(QStringLiteral("ui/general/deleteMode"),
                   QStringLiteral("permanent"));   // 不触碰真实回收站

        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(grid);
        QTRY_VERIFY(grid->contentHeight() > 0);
        auto* del = window.findChild<QAction*>(QStringLiteral("fbDelete"));
        QVERIFY(del);

        // 焦点文件夹:删除不动作。
        grid->selectByPath(d.filePath(QStringLiteral("sub")));
        del->trigger();
        QVERIFY(QFileInfo::exists(d.filePath(QStringLiteral("sub"))));

        // 焦点文件:删除后文件消失,重扫后状态栏总计随之减一。
        grid->selectByPath(f0);
        answerDeleteConfirm(true);
        del->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(f0), 5000);
        QVERIFY(QFileInfo::exists(f1));
        auto* left = window.findChild<QLabel*>(QStringLiteral("fbStatusLeft"));
        QVERIFY(left);
        QTRY_VERIFY_WITH_TIMEOUT(left->text().contains(QStringLiteral("1 张图片")), 5000);
        m_cfg->set(QStringLiteral("ui/general/deleteMode"),
                   QStringLiteral("trash"));   // 复位,防串号后续用例
    }

    void multiSelectionSyncsViewsAndDeletesSelectedFiles() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        QVERIFY(dir.mkdir(QStringLiteral("keep-folder")));
        const QString a = dir.filePath(QStringLiteral("a.png"));
        const QString b = dir.filePath(QStringLiteral("b.png"));
        const QString keep = dir.filePath(QStringLiteral("keep.png"));
        writePng(a, 20, 20);
        writePng(b, 20, 20);
        writePng(keep, 20, 20);
        m_cfg->set(QStringLiteral("ui/general/deleteMode"),
                   QStringLiteral("permanent"));

        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* grid = window.findChild<ThumbnailGridView*>();
        auto* details = window.findChild<BrowseDetailsView*>();
        QVERIFY(grid && details);
        QTRY_VERIFY(grid->contentHeight() > 0);

        grid->selectPaths({a, b}, b);
        QCOMPARE(grid->selectedPaths().size(), 2);
        QVERIFY(grid->selectedPaths().contains(a));
        QVERIFY(grid->selectedPaths().contains(b));
        QCOMPARE(details->selectedPaths(), grid->selectedPaths());
        QVERIFY(window.findChild<QAction*>(QStringLiteral("fbCopyTo"))->isEnabled());
        QVERIFY(window.findChild<QAction*>(QStringLiteral("fbMoveTo"))->isEnabled());
        QVERIFY(!window.findChild<QAction*>(QStringLiteral("fbRename"))->isEnabled());
        auto* deleteAction = window.findChild<QAction*>(QStringLiteral("fbDelete"));
        QVERIFY(deleteAction && deleteAction->isEnabled());

        answerDeleteConfirm(true);
        deleteAction->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!QFileInfo::exists(a) && !QFileInfo::exists(b), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(
            window.findChild<QDialog*>(QStringLiteral("fbFileProgress")) == nullptr,
            5000);
        QVERIFY(QFileInfo::exists(keep));
        QVERIFY(QFileInfo::exists(dir.filePath(QStringLiteral("keep-folder"))));
        m_cfg->set(QStringLiteral("ui/general/deleteMode"), QStringLiteral("trash"));
    }

    void renameCopyAndMoveSelectedFiles() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir source(tmp.path());
        QVERIFY(source.mkdir(QStringLiteral("copy-target")));
        QVERIFY(source.mkdir(QStringLiteral("move-target")));
        const QString copyDir = source.absoluteFilePath(QStringLiteral("copy-target"));
        const QString moveDir = source.absoluteFilePath(QStringLiteral("move-target"));
        const QString a = source.absoluteFilePath(QStringLiteral("a.png"));
        const QString b = source.absoluteFilePath(QStringLiteral("b.png"));
        writePng(a, 20, 20);
        writePng(b, 20, 20);

        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* grid = window.findChild<ThumbnailGridView*>();
        auto* model = window.findChild<BrowseModel*>();
        auto* rename = window.findChild<QAction*>(QStringLiteral("fbRename"));
        auto* copy = window.findChild<QAction*>(QStringLiteral("fbCopyTo"));
        auto* move = window.findChild<QAction*>(QStringLiteral("fbMoveTo"));
        QVERIFY(grid && model && rename && copy && move);
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);

        // 单选重命名，完成后浏览模型自动刷新。
        grid->selectByPath(a);
        QVERIFY(rename->isEnabled());
        acceptNextRenameDialog(QStringLiteral("renamed.png"));
        rename->trigger();
        const QString renamed = source.absoluteFilePath(QStringLiteral("renamed.png"));
        QVERIFY(!QFileInfo::exists(a));
        QVERIFY(QFileInfo::exists(renamed));
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);

        // 两个文件一次复制；源文件与目标副本均保留。
        grid->selectPaths({renamed, b}, b);
        QVERIFY(copy->isEnabled());
        acceptNextDirectoryDialog(copyDir);
        copy->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(
            QFileInfo::exists(QDir(copyDir).absoluteFilePath("renamed.png"))
                && QFileInfo::exists(QDir(copyDir).absoluteFilePath("b.png")),
            5000);
        QTRY_VERIFY_WITH_TIMEOUT(
            window.findChild<QDialog*>(QStringLiteral("fbFileProgress")) == nullptr,
            5000);
        QVERIFY(QFileInfo::exists(renamed));
        QVERIFY(QFileInfo::exists(b));

        // 同一选择集批量移动；源消失、目标齐全，完成后源目录模型刷新。
        QVERIFY(move->isEnabled());
        acceptNextDirectoryDialog(moveDir);
        move->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(
            !QFileInfo::exists(renamed) && !QFileInfo::exists(b)
                && QFileInfo::exists(QDir(moveDir).absoluteFilePath("renamed.png"))
                && QFileInfo::exists(QDir(moveDir).absoluteFilePath("b.png")),
            5000);
        QTRY_VERIFY_WITH_TIMEOUT(
            window.findChild<QDialog*>(QStringLiteral("fbFileProgress")) == nullptr,
            5000);
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);
        QCOMPARE(model->totalImages(), 0);
    }

    // B2-11 同名冲突:多选复制先数出冲突数,第一个冲突框就写明「共 N 个」;选「全部保留
    // 两者」后其余冲突不再询问。
    void batchConflictsCountAndApplyToAll() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir source(tmp.path());
        QVERIFY(source.mkdir(QStringLiteral("target")));
        const QDir target(source.absoluteFilePath(QStringLiteral("target")));
        QStringList files;
        for (const char* name : {"a.png", "b.png", "c.png"}) {
            files << source.absoluteFilePath(QLatin1String(name));
            writePng(files.last(), 20, 20);
        }
        writePng(target.absoluteFilePath(QStringLiteral("a.png")), 10, 10);
        writePng(target.absoluteFilePath(QStringLiteral("b.png")), 10, 10);
        m_cfg->remove(QStringLiteral("ui/general/confirmOverwrite"));

        int asked = 0;
        QString progress;
        bool offeredAll = false;
        FileBrowserWindow window(m_ctx);
        window.resize(1000, 700);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* grid = window.findChild<ThumbnailGridView*>();
        auto* model = window.findChild<BrowseModel*>();
        auto* copy = window.findChild<QAction*>(QStringLiteral("fbCopyTo"));
        QVERIFY(grid && model && copy);
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);
        grid->selectPaths(files, files.last());

        QTimer poll;
        poll.setInterval(10);
        connect(&poll, &QTimer::timeout, &poll, [&] {
            QWidget* dialog = QApplication::activeModalWidget();
            if (!dialog || dialog->objectName() != QLatin1String("fbTransferConflict")) return;
            ++asked;
            if (auto* body = dialog->findChild<QLabel*>(QStringLiteral("conflictBody")))
                progress = body->text();
            auto* keepAll = dialog->findChild<QPushButton*>(QStringLiteral("conflictKeepAll"));
            offeredAll = keepAll != nullptr;
            if (keepAll) keepAll->click(); else dialog->close();
        });
        poll.start();
        acceptNextDirectoryDialog(target.path());
        copy->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(
            QFileInfo::exists(target.absoluteFilePath(QStringLiteral("a (1).png")))
                && QFileInfo::exists(target.absoluteFilePath(QStringLiteral("b (1).png")))
                && QFileInfo::exists(target.absoluteFilePath(QStringLiteral("c.png"))),
            5000);
        poll.stop();
        QCOMPARE(asked, 1);
        QVERIFY(offeredAll);
        QVERIFY2(progress.contains(QStringLiteral("3 个文件"))
                     && progress.contains(QStringLiteral("共 2 个")), qPrintable(progress));
        QTRY_VERIFY_WITH_TIMEOUT(
            window.findChild<QDialog*>(QStringLiteral("fbFileProgress")) == nullptr,
            5000);
    }

    void currentFileOperationsRespectCancel_data() {
        QTest::addColumn<QString>("operation");
        QTest::newRow("rename") << QStringLiteral("fbRename");
        QTest::newRow("move") << QStringLiteral("fbMoveTo");
        QTest::newRow("delete") << QStringLiteral("fbDelete");
    }

    void currentFileOperationsRespectCancel() {
        QFETCH(QString, operation);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath(QStringLiteral("current.png"));
        writePng(path, 30, 20);
        QVERIFY(QDir(temp.path()).mkdir(QStringLiteral("target")));
        const QString targetDir = temp.filePath(QStringLiteral("target"));
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BrowseGuard"));
        cfg.set(QStringLiteral("ui/general/deleteMode"), QStringLiteral("permanent"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        DocumentChangeProbe guard;
        ctx.services()->registerService<janus::uikit::IDocumentChangeUiService>(&guard);
        const auto unregister = qScopeGuard([&] {
            ctx.services()->unregisterService<janus::uikit::IDocumentChangeUiService>();
        });
        QVERIFY(ctx.document()->open(path));
        QTRY_VERIFY(!ctx.document()->currentImage().isNull());
        const auto revision = ctx.document()->stateRevision();
        FileBrowserWindow window(&ctx);
        window.setDirectory(temp.path());
        auto* model = window.findChild<BrowseModel*>();
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(model && grid);
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);
        grid->selectByPath(path);
        auto* action = window.findChild<QAction*>(operation);
        QVERIFY(action && action->isEnabled());
        if (operation == QStringLiteral("fbRename"))
            acceptNextRenameDialog(QStringLiteral("renamed.png"));
        else if (operation == QStringLiteral("fbMoveTo"))
            acceptNextDirectoryDialog(targetDir);
        action->trigger();
        QCOMPARE(guard.calls, 1);
        QVERIFY(QFileInfo::exists(path));
        QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("renamed.png"))));
        QVERIFY(!QFileInfo::exists(QDir(targetDir).filePath(QStringLiteral("current.png"))));
        QVERIFY(ctx.document()->isOpen());
        QCOMPARE(ctx.document()->currentPath(), path);
        QCOMPARE(ctx.document()->stateRevision(), revision);
        QVERIFY(!window.findChild<QDialog*>(QStringLiteral("fbFileProgress")));
    }

    void unrelatedDeleteAndBrowserRefreshDoNotPrompt() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString current = temp.filePath(QStringLiteral("current.png"));
        const QString other = temp.filePath(QStringLiteral("other.png"));
        writePng(current, 30, 20);
        writePng(other, 30, 20);
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BrowseGuard"));
        cfg.set(QStringLiteral("ui/general/deleteMode"), QStringLiteral("permanent"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        DocumentChangeProbe guard;
        ctx.services()->registerService<janus::uikit::IDocumentChangeUiService>(&guard);
        const auto unregister = qScopeGuard([&] {
            ctx.services()->unregisterService<janus::uikit::IDocumentChangeUiService>();
        });
        QVERIFY(ctx.document()->open(current));
        QTRY_VERIFY(!ctx.document()->currentImage().isNull());
        const auto revision = ctx.document()->stateRevision();
        FileBrowserWindow window(&ctx);
        window.setDirectory(temp.path());
        auto* model = window.findChild<BrowseModel*>();
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(model && grid);
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);
        grid->selectByPath(other);
        auto* action = window.findChild<QAction*>(QStringLiteral("fbDelete"));
        QVERIFY(action && action->isEnabled());
        answerDeleteConfirm(true);   // 删除本身仍要确认;用例关心的是不弹未保存编辑提示
        action->trigger();
        QTRY_VERIFY(!QFileInfo::exists(other));
        QTRY_VERIFY(!window.findChild<QDialog*>(QStringLiteral("fbFileProgress")));
        auto* refresh = findActionByText(&window, QStringLiteral("刷新"));
        QVERIFY(refresh);
        refresh->trigger();
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);
        QCOMPARE(guard.calls, 0);
        QVERIFY(QFileInfo::exists(current));
        QCOMPARE(ctx.document()->currentPath(), current);
        QCOMPARE(ctx.document()->stateRevision(), revision);
    }

    void changedDocumentDuringConfirmationCancelsStaleDelete() {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString a = temp.filePath(QStringLiteral("a.png"));
        const QString b = temp.filePath(QStringLiteral("b.png"));
        writePng(a, 30, 20);
        writePng(b, 40, 30);
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"), QStringLiteral("BrowseGuard"));
        cfg.set(QStringLiteral("ui/general/deleteMode"), QStringLiteral("permanent"));
        janus::core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        DocumentChangeProbe guard;
        ctx.services()->registerService<janus::uikit::IDocumentChangeUiService>(&guard);
        const auto unregister = qScopeGuard([&] {
            ctx.services()->unregisterService<janus::uikit::IDocumentChangeUiService>();
        });
        QVERIFY(ctx.document()->open(a));
        QTRY_VERIFY(!ctx.document()->currentImage().isNull());
        FileBrowserWindow window(&ctx);
        window.setDirectory(temp.path());
        auto* model = window.findChild<BrowseModel*>();
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(model && grid);
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);
        grid->selectByPath(a);
        auto* action = window.findChild<QAction*>(QStringLiteral("fbDelete"));
        QVERIFY(action && action->isEnabled());
        guard.confirm = [&] {
            action->trigger(); // A nested event must not launch a second operation.
            return ctx.document()->open(b);
        };
        action->trigger();
        QCOMPARE(guard.calls, 1);
        QVERIFY(QFileInfo::exists(a));
        QVERIFY(QFileInfo::exists(b));
        QCOMPARE(ctx.document()->currentPath(), b);
        QVERIFY(!window.findChild<QDialog*>(QStringLiteral("fbFileProgress")));
    }

    // B1 star 角标联动:注册假 IFavoritesService → 模型就绪后网格收到
    // 收藏集;favorites.changed 事件 → 重查服务刷新;注销后重扫无星。
    void starBadgeFollowsServiceAndEvents() {
        struct FakeFavorites final : janus::plugin::IFavoritesService {
            QStringList paths;
            bool contains(const QString& p) const override { return paths.contains(p); }
            bool toggle(const QString& p) override {
                if (paths.removeAll(p) > 0) return false;
                paths << p;
                return true;
            }
            QStringList allPaths() const override { return paths; }
        };

        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        const QString s0 = d.filePath(QStringLiteral("s0.png"));
        const QString s1 = d.filePath(QStringLiteral("s1.png"));
        writePng(s0, 20, 20);
        writePng(s1, 20, 20);

        FakeFavorites fake;
        fake.paths << s0;
        m_ctx->services()->registerService<janus::plugin::IFavoritesService>(&fake);

        {
            FileBrowserWindow window(m_ctx);
            window.resize(1000, 700);
            window.setDirectory(tmp.path());
            window.show();
            QVERIFY(QTest::qWaitForWindowExposed(&window));
            auto* grid = window.findChild<ThumbnailGridView*>();
            QVERIFY(grid);
            QTRY_VERIFY(grid->contentHeight() > 0);
            QTRY_VERIFY(grid->isStarredForTest(s0));   // 模型就绪即注入
            QVERIFY(!grid->isStarredForTest(s1));

            fake.toggle(s1);   // 服务侧变化 + 广播 → 浏览器重查刷新
            m_ctx->eventBus()->publish(QStringLiteral("favorites.changed"),
                                       {{QStringLiteral("path"), s1},
                                        {QStringLiteral("favorited"), true}});
            QTRY_VERIFY(grid->isStarredForTest(s1));

            // 插件卸载语义:注销服务 + 补发一次变化广播 → 既有窗口清星
            // (FavoritesPlugin::shutdown 同序,Codex 审核中级项回归)。
            m_ctx->services()->unregisterService<janus::plugin::IFavoritesService>();
            m_ctx->eventBus()->publish(QStringLiteral("favorites.changed"));
            QTRY_VERIFY(!grid->isStarredForTest(s0));
            QTRY_VERIFY(!grid->isStarredForTest(s1));
        }

        // 服务缺席:新窗口优雅无星。
        FileBrowserWindow bare(m_ctx);
        bare.resize(1000, 700);
        bare.setDirectory(tmp.path());
        bare.show();
        QVERIFY(QTest::qWaitForWindowExposed(&bare));
        auto* grid2 = bare.findChild<ThumbnailGridView*>();
        QVERIFY(grid2);
        QTRY_VERIFY(grid2->contentHeight() > 0);
        QVERIFY(!grid2->isStarredForTest(s0));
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

    // F21 片4:归档链 E2E——磁盘见档→激活进归档→chrome/护栏→虚拟目录→
    // 图片激活发 openArchiveImageRequested(双凭)→关闭回磁盘+护栏恢复。
    void archiveBrowseChainGuardsAndOpen() {
#ifndef JANUS_TEST_HAS_LIBARCHIVE
        QSKIP("libarchive not available in this build");
#else
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        writePng(QDir(tmp.path()).filePath("plain.png"), 20, 20);
        const QString cbz = QDir(tmp.path()).absoluteFilePath("Comic.cbz");
        QVERIFY(writeZipFx(cbz, {
            {QByteArray("ch01/001.png"), pngBytes(QColor(200, 30, 30))},
            {QByteArray("cover.png"), pngBytes(QColor(30, 200, 30))},
        }));

        FileBrowserWindow window(m_ctx);
        window.resize(1100, 720);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* model = window.findChild<BrowseModel*>();
        auto* grid = window.findChild<ThumbnailGridView*>();
        auto* arcBar = window.findChild<janus::ui::ArchiveModeBar*>();
        auto* arcTree = window.findChild<janus::ui::ArchiveTreePanel*>();
        QVERIFY(model && grid && arcBar && arcTree);
        QTRY_VERIFY(grid->contentHeight() > 0);
        QCOMPARE(model->totalArchives(), 1);          // 磁盘网格收编压缩包
        QVERIFY(!arcBar->isVisibleTo(&window));

        // 激活压缩包 → 进归档,QTRY Ready。
        grid->selectByPath(cbz);
        grid->activateFocused();
        QTRY_COMPARE_WITH_TIMEOUT(model->state(), BrowseModel::State::Ready, 15000);
        QVERIFY(model->isArchiveMode());
        QVERIFY(arcBar->isVisibleTo(&window));        // 模式条就位
        QVERIFY(!arcBar->isLoadingForTest());
        QVERIFY(arcTree->isVisibleTo(&window));       // 左栏切虚拟树
        // 护栏:删除/放映/新建文件夹置灰,面包屑归档段在。
        QAction* del = window.findChild<QAction*>(QStringLiteral("fbDelete"));
        QAction* slide = window.findChild<QAction*>(QStringLiteral("fbSlideshow"));
        auto* newFolder =
            window.findChild<QPushButton*>(QStringLiteral("fbNewFolder"));
        QVERIFY(del && !del->isEnabled());
        QVERIFY(slide && !slide->isEnabled());
        QVERIFY(newFolder && !newFolder->isEnabled());
        // F27 片5:归档态过滤段置灰(effective 恒 All,二审 M5)。
        auto* kindCombo =
            window.findChild<QComboBox*>(QStringLiteral("fbKindFilter"));
        QVERIFY(kindCombo && !kindCombo->isEnabled());
        auto* crumbs = window.findChild<BreadcrumbBar*>();
        bool sawArcSeg = false;
        for (auto* b : crumbs->findChildren<QToolButton*>())
            if (b->property("janusCrumbArc").toBool()) sawArcSeg = true;
        QVERIFY(sawArcSeg);

        // 虚拟目录进入(条目 path=relPath 可预知)。
        grid->selectByPath(QStringLiteral("ch01"));
        grid->activateFocused();
        QTRY_COMPARE(model->archiveInnerDir(), QStringLiteral("ch01"));
        QCOMPARE(model->totalImages(), 1);

        // 图片激活 → openArchiveImageRequested(archivePath, id, displayPath)。
        QString imgPath;
        for (int g = 0; g < model->groupCount() && imgPath.isEmpty(); ++g)
            for (int r = 0; r < model->itemCount(g); ++r) {
                const auto& e = model->entryAt(g, r);
                if (!e.isFolder) { imgPath = e.path; break; }
            }
        QVERIFY(!imgPath.isEmpty());
        QSignalSpy arcOpen(&window, &FileBrowserWindow::openArchiveImageRequested);
        QSignalSpy plainOpen(&window, &FileBrowserWindow::openImageRequested);
        grid->selectByPath(imgPath);
        grid->activateFocused();
        QCOMPARE(arcOpen.count(), 1);
        QCOMPARE(plainOpen.count(), 0);               // 不得走磁盘打开通道
        QCOMPARE(arcOpen.at(0).at(0).toString(), cbz);
        QCOMPARE(arcOpen.at(0).at(1).toInt(), 0);     // ch01/001.png 自然序首位
        QCOMPARE(arcOpen.at(0).at(2).toString(), QStringLiteral("ch01/001.png"));

        // 关闭压缩包 → 回磁盘,护栏恢复,模式条隐藏。
        model->leaveArchive();
        QTRY_COMPARE_WITH_TIMEOUT(model->state(), BrowseModel::State::Ready, 15000);
        QVERIFY(!model->isArchiveMode());
        QVERIFY(!arcBar->isVisibleTo(&window));
        // 离档后文件操作恢复为“按选择启用”；先选磁盘图片再验护栏解除。
        grid->selectByPath(QDir(tmp.path()).absoluteFilePath(QStringLiteral("plain.png")));
        QVERIFY(del->isEnabled());
        QVERIFY(slide->isEnabled());
        QVERIFY(newFolder->isEnabled());
        QVERIFY(kindCombo->isEnabled());   // F27 片5:退档过滤段解禁
#endif
    }

    // F27 片5:视频链 E2E——状态栏「M 段视频」计数、过滤段换挡视图集、
    // 视频激活分流外部信号(不得走看图窗通道)、焦点兜底请求真发起。
    void videoChainFilterActivationAndStatus() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir dd(tmp.path());
        writePng(dd.filePath("pic.png"), 20, 20);
        const QString vmp4 = dd.absoluteFilePath("v.mp4");
        { QFile f(vmp4); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }

        FileBrowserWindow window(m_ctx);
        // 片5复核低2:spy 必须先于首次网格绘制建立——快速终态失败会在
        // spy 之后建时先入负缓存,兜底请求被吞,QTRY 假红。断言语义为
        // 链路级(paint/兜底任一入口的请求真发起并失败回投)。
        QSignalSpy failed(janus::ui::VideoThumbQueue::instance(),
                          &janus::ui::VideoThumbQueue::thumbFailed);
        window.resize(1100, 720);
        window.setDirectory(tmp.path());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* model = window.findChild<BrowseModel*>();
        auto* grid = window.findChild<ThumbnailGridView*>();
        QVERIFY(model && grid);
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);

        // 状态栏:图片与视频双计数(视频不算「张图片」,二审 M5 口径)。
        auto* statusLeft =
            window.findChild<QLabel*>(QStringLiteral("fbStatusLeft"));
        QVERIFY(statusLeft);
        QTRY_VERIFY2(statusLeft->text().contains(QStringLiteral("1 段视频")),
                     qPrintable(statusLeft->text()));
        QVERIFY(statusLeft->text().contains(QStringLiteral("1 张图片")));

        // 收集当前文件条目集合的辅助。
        auto filePaths = [model] {
            QStringList out;
            for (int g = 0; g < model->groupCount(); ++g)
                for (int r = 0; r < model->itemCount(g); ++r) {
                    const auto& e = model->entryAt(g, r);
                    if (!e.isFolder) out << e.path;
                }
            return out;
        };
        QCOMPARE(filePaths().size(), 2);

        // 过滤段换挡:视频档只余 v.mp4;回全部恢复两条。
        auto* kindCombo =
            window.findChild<QComboBox*>(QStringLiteral("fbKindFilter"));
        QVERIFY(kindCombo && kindCombo->isEnabled());
        kindCombo->setCurrentIndex(
            kindCombo->findData(int(BrowseModel::KindFilter::Videos)));
        QTRY_COMPARE(filePaths(), QStringList{vmp4});
        QCOMPARE(model->kindFilter(), BrowseModel::KindFilter::Videos);

        // 激活分流 + 提取链路。selectByPath 触发焦点(旁表无 meta→兜底
        // request;网格 paint 是另一入口,队列去重)——假 mp4 提取必失败,
        // thumbFailed(vmp4) 到达即证请求链真发起(终态/暂态不限定)。
        QSignalSpy vopen(&window,
                         &FileBrowserWindow::openVideoExternallyRequested);
        QSignalSpy iopen(&window, &FileBrowserWindow::openImageRequested);
        grid->selectByPath(vmp4);
        grid->activateFocused();
        QCOMPARE(vopen.count(), 1);
        QCOMPARE(vopen.at(0).at(0).toString(), vmp4);
        QCOMPARE(iopen.count(), 0);   // 不得走看图窗通道
        auto sawVideoFail = [&failed, &vmp4] {
            for (int i = 0; i < failed.count(); ++i)
                if (failed.at(i).at(0).toString() == vmp4) return true;
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(sawVideoFail(), 10000);

        // 片5复核中1 回归:源切换清进程级负缓存——切走再回来,同一坏
        // 视频的请求须能**再次**发起(修复后的文件才有翻身机会;此前
        // invalidate 未接生产链,负缓存存活到进程退出)。
        const int failsBefore = failed.count();
        QTemporaryDir other; QVERIFY(other.isValid());
        writePng(QDir(other.path()).filePath("o.png"), 8, 8);
        window.setDirectory(other.path());
        // Videos 档下纯图片目录=Empty(过滤后组空,请求态跨目录保持)。
        QTRY_COMPARE(model->state(), BrowseModel::State::Empty);
        window.setDirectory(tmp.path());
        QTRY_COMPARE(model->state(), BrowseModel::State::Ready);
        grid->selectByPath(vmp4);   // 焦点兜底再触发(负缓存已随源切清)
        QTRY_VERIFY_WITH_TIMEOUT(failed.count() > failsBefore, 10000);

        // 回「全部」:两条俱在(请求态恢复语义)。
        kindCombo->setCurrentIndex(
            kindCombo->findData(int(BrowseModel::KindFilter::All)));
        QTRY_COMPARE(filePaths().size(), 2);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(FileBrowserWindowE2E, FileBrowserWindowE2ETest)
#include "FileBrowserWindowE2ETest.moc"
