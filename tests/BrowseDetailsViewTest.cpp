#include "BrowseDetailsView.h"
#include "BrowseModel.h"
#include "ThumbnailLoader.h"
#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest/QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QIcon>
#include <QModelIndex>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeView>

using janus::ui::BrowseModel;
using janus::ui::BrowseDetailsView;

static void writePng(const QString& p, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray); img.save(p, "PNG");
}

static bool deliverReady(janus::ui::ThumbnailLoader* loader,
                         const QString& path, const QImage& image,
                         const QModelIndex& thumbnail) {
    QCoreApplication::processEvents();
    if (!QMetaObject::invokeMethod(loader, "ready", Qt::DirectConnection,
                                   Q_ARG(QString, path), Q_ARG(QImage, image)))
        return false;
    return !thumbnail.data(Qt::DecorationRole).value<QIcon>().isNull();
}

class BrowseDetailsViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg=nullptr; janus::core::CoreContext* m_ctx=nullptr;
private slots:
    void hiddenBrowserDropsItemAndCacheReferencesAndReloads() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        writePng(QDir(directory.path()).filePath("release.png"), 128, 96);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view;
        auto* loader = new janus::ui::ThumbnailLoader(m_ctx->imageSources());
        view.setThumbnailLoader(loader);
        view.setModel(&model);
        view.resize(800, 500);
        view.show();
        model.setDirectory(directory.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* items = tree->model();
        const auto thumbnail = items->index(0, 0, items->index(0, 0));
        const auto hasIcon = [&] { return !items->data(thumbnail, Qt::DecorationRole).value<QIcon>().isNull(); };
        QTRY_VERIFY(hasIcon());
        QSignalSpy results(loader, &janus::ui::ThumbnailLoader::ready);
        view.hide();
        QVERIFY(!hasIcon());
        QTRY_VERIFY(!loader->busy());
        QVERIFY(!hasIcon());
        view.show();
        QTRY_VERIFY(hasIcon());
        QVERIFY(results.count() > 0); // Fresh decode: no hidden QIcon cache retained.
    }

    // Holder-index候选：万行模型只回填一个可视条目，隐藏时仍须释放该行
    // 的 QIcon；测试不依赖诊断属性，只验证稀疏持有者的生命周期契约。
    void sparseRowsReleaseInstalledHolders() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QDir d(directory.path());
        const QString seed = d.filePath(QStringLiteral("seed.png"));
        writePng(seed, 2, 2);
        constexpr int kRows = 1024;
        for (int i = 0; i < kRows; ++i) {
            const QString path = d.filePath(
                QStringLiteral("img_%1.png").arg(i, 4, 10, QLatin1Char('0')));
            QVERIFY(QFile::copy(seed, path));
        }

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view;
        auto* loader = new janus::ui::ThumbnailLoader(nullptr);
        view.setThumbnailLoader(loader);
        view.setModel(&model);
        view.resize(800, 500);
        view.show();
        model.setDirectory(directory.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* m = tree->model();
        QTRY_COMPARE(m->rowCount(), 1);
        const QModelIndex group = m->index(0, 0);
        QTRY_COMPARE(m->rowCount(group), kRows + 1); // seed + copied rows
        const QModelIndex thumbnail = m->index(0, 0, group);
        const QString path = m->data(m->index(0, 1, group), Qt::UserRole)
                                 .toString();
        QVERIFY(!path.isEmpty());
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(Qt::red);
        QTRY_VERIFY_WITH_TIMEOUT(deliverReady(loader, path, image, thumbnail),
                                 5000);
        QVERIFY(!m->data(thumbnail, Qt::DecorationRole)
                     .value<QIcon>().isNull());

        view.hide();
        QTRY_VERIFY(m->data(thumbnail, Qt::DecorationRole)
                        .value<QIcon>().isNull());
    }

    // Holder 指针必须在 model reset 前清空：旧目录已有图标时重建，迟到
    // 结果不得访问旧 QStandardItem，新目录仍可正常回填。
    void rebuildClearsHoldersBeforeModelReset() {
        QTemporaryDir oldDir;
        QTemporaryDir newDir;
        QVERIFY(oldDir.isValid() && newDir.isValid());
        writePng(QDir(oldDir.path()).filePath(QStringLiteral("old.png")), 8, 8);
        writePng(QDir(newDir.path()).filePath(QStringLiteral("new.png")), 8, 8);
        const QString oldPath = QDir(oldDir.path()).absoluteFilePath("old.png");
        const QString newPath = QDir(newDir.path()).absoluteFilePath("new.png");

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view;
        auto* loader = new janus::ui::ThumbnailLoader(nullptr);
        view.setThumbnailLoader(loader);
        view.setModel(&model);
        view.resize(800, 500);
        view.show();
        model.setDirectory(oldDir.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* m = tree->model();
        QTRY_COMPARE(m->rowCount(), 1);
        const QModelIndex oldGroup = m->index(0, 0);
        const QModelIndex oldThumb = m->index(0, 0, oldGroup);
        QTRY_VERIFY(oldThumb.isValid());
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(Qt::green);
        QTRY_VERIFY_WITH_TIMEOUT(
            deliverReady(loader, oldPath, image, oldThumb), 5000);

        model.setDirectory(newDir.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        QTRY_COMPARE(m->rowCount(), 1);
        const QModelIndex newGroup = m->index(0, 0);
        const QModelIndex newThumb = m->index(0, 0, newGroup);
        QCOMPARE(m->data(m->index(0, 1, newGroup), Qt::UserRole).toString(),
                 newPath);
        QVERIFY(m->data(newThumb, Qt::DecorationRole).value<QIcon>().isNull());

        // 旧目录迟到结果必须丢弃，且不得触及已清空 holder 集合中的旧指针。
        QVERIFY(QMetaObject::invokeMethod(loader, "ready",
                                          Qt::DirectConnection,
                                          Q_ARG(QString, oldPath),
                                          Q_ARG(QImage, image)));
        QVERIFY(m->data(newThumb, Qt::DecorationRole).value<QIcon>().isNull());
        QTRY_VERIFY_WITH_TIMEOUT(
            deliverReady(loader, newPath, image, newThumb), 5000);
    }

    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("Details"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
    }
    void cleanupTestCase() { delete m_ctx; delete m_cfg; }

    void rowsReflectModelItems() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("a.png"), 10, 10);
        writePng(d.filePath("b.png"), 10, 10);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view; view.setModel(&model);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        // 顶层应有 1 个分组（图像），其下 2 行
        QTRY_VERIFY(tree->model());
        QCOMPARE(tree->model()->rowCount(), 1);
        QCOMPARE(tree->model()->rowCount(tree->model()->index(0, 0)), 2);
    }

    void entryRowCarriesPathAndColumns() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("only.png"), 10, 10);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view; view.setModel(&model);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* m = tree->model();
        QTRY_COMPARE(m->rowCount(), 1);
        const QModelIndex group = m->index(0, 0);
        QVERIFY(m->data(group, Qt::UserRole).toString().isEmpty());   // 分组头无路径
        QCOMPARE(m->rowCount(group), 1);
        // 片4 列序:缩略|名称|类型|日期|大小|尺寸(名称列携路径)。
        const QModelIndex cName = m->index(0, 1, group);
        const QString path = m->data(cName, Qt::UserRole).toString();
        QVERIFY(!path.isEmpty());
        QCOMPARE(path, QDir(tmp.path()).absoluteFilePath("only.png"));
        const QModelIndex cDim = m->index(0, 5, group);
        QCOMPARE(m->data(cDim).toString(), QStringLiteral("10×10"));
    }

    // 片4:详情视图名称旁收藏星(设计 .det-name .star)——注入收藏集后,
    // 收藏条目名称列带星 icon,未收藏无;重注空集移除。
    void starredEntryShowsIconOnName() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("fav.png"), 10, 10);
        writePng(d.filePath("plain.png"), 10, 10);
        const QString fav = d.absoluteFilePath("fav.png");
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        BrowseDetailsView view; view.setModel(&model);
        view.setStarredPaths({fav});
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* m = tree->model();
        QTRY_COMPARE(m->rowCount(), 1);
        const QModelIndex group = m->index(0, 0);
        QCOMPARE(m->rowCount(group), 2);
        const QModelIndex rowFav   = m->index(0, 1, group);   // fav.png(名称升序)
        const QModelIndex rowPlain = m->index(1, 1, group);
        QCOMPARE(m->data(rowFav, Qt::UserRole).toString(), fav);
        QVERIFY(!m->data(rowFav, Qt::DecorationRole).value<QIcon>().isNull());
        QVERIFY(m->data(rowPlain, Qt::DecorationRole).value<QIcon>().isNull());

        view.setStarredPaths({});                              // 清空:星移除
        QTRY_VERIFY(tree->model()
                        ->data(tree->model()->index(0, 1, tree->model()->index(0, 0)),
                               Qt::DecorationRole).value<QIcon>().isNull());
    }

    // 片4:缩略列——图片行 loader 异步回填 icon;文件夹行立即持青
    // folder 图,类型「文件夹」/大小「N 项」/尺寸「—」;分组行跨全列。
    void thumbColumnFillsAsyncAndFolderContract() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir(QStringLiteral("sub")));
        writePng(QDir(d.filePath(QStringLiteral("sub")))
                     .filePath(QStringLiteral("in.png")), 12, 12);
        writePng(d.filePath(QStringLiteral("pic.png")), 12, 12);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        BrowseDetailsView view;
        view.setThumbnailLoader(new janus::ui::ThumbnailLoader(
            m_ctx->imageSources()));
        view.setModel(&model);
        // 复核修正:缩略请求只按可视区发(隐藏态不解码),须可见才回填。
        view.resize(640, 480);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* m = tree->model();
        QTRY_VERIFY(m->rowCount() >= 1);

        // 找文件夹行与图片行(分组布局按模式,逐组扫)。
        QModelIndex folderThumb, folderType, folderSize, folderDim, picThumb;
        for (int g = 0; g < m->rowCount(); ++g) {
            const QModelIndex group = m->index(g, 0);
            QVERIFY(tree->isFirstColumnSpanned(g, QModelIndex()));   // 跨列
            for (int r = 0; r < m->rowCount(group); ++r) {
                const QString p =
                    m->data(m->index(r, 1, group), Qt::UserRole).toString();
                if (p.endsWith(QStringLiteral("sub"))) {
                    folderThumb = m->index(r, 0, group);
                    folderType  = m->index(r, 2, group);
                    folderSize  = m->index(r, 4, group);
                    folderDim   = m->index(r, 5, group);
                } else if (p.endsWith(QStringLiteral("pic.png"))) {
                    picThumb = m->index(r, 0, group);
                }
            }
        }
        QVERIFY(folderThumb.isValid() && picThumb.isValid());
        // 文件夹:立即持图 + 三列文案契约。
        QVERIFY(!m->data(folderThumb, Qt::DecorationRole)
                     .value<QIcon>().isNull());
        QCOMPARE(m->data(folderType).toString(), QStringLiteral("文件夹"));
        QCOMPARE(m->data(folderSize).toString(), QStringLiteral("1 项"));
        QCOMPARE(m->data(folderDim).toString(), QStringLiteral("—"));
        // 图片:loader 异步回填。
        QTRY_VERIFY_WITH_TIMEOUT(
            !m->data(picThumb, Qt::DecorationRole).value<QIcon>().isNull(),
            5000);
        // 复核修正:条目行高须容下缩略档(uniformRowHeights 曾以分组头
        // 定高全体致裁切);列宽须容缩进+图宽。
        QVERIFY(!tree->uniformRowHeights());
        QVERIFY(tree->visualRect(picThumb).height()
                >= tree->iconSize().height());
        // 终轮复核中4:分组子行+根装饰=两级缩进,列宽须整体容下。
        QVERIFY(tree->columnWidth(0)
                >= 2 * tree->indentation() + tree->iconSize().width());
    }

    // 复核修正(片3+4 低级项):迟到结果集成边界——旧目录 ready 迟到于
    // 重建时不得填入新模型;回填走路径索引而非线性扫。用无 registry 的
    // loader 杜绝真实解码,经元对象系统手动激活 ready 构造时序。
    void lateReadyBackfillsByIndexAndDropsUnknown() {
        QTemporaryDir tmpA; QVERIFY(tmpA.isValid());
        QTemporaryDir tmpB; QVERIFY(tmpB.isValid());
        writePng(QDir(tmpA.path()).filePath("old.png"), 10, 10);
        writePng(QDir(tmpB.path()).filePath("new.png"), 10, 10);
        const QString oldPath = QDir(tmpA.path()).absoluteFilePath("old.png");
        const QString newPath = QDir(tmpB.path()).absoluteFilePath("new.png");

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view;
        auto* loader = new janus::ui::ThumbnailLoader(nullptr);  // 只作信号源
        view.setThumbnailLoader(loader);
        view.setModel(&model);
        view.resize(800, 500);
        view.show(); // Only requested thumbnails of a visible view are admitted.
        model.setDirectory(tmpA.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        model.setDirectory(tmpB.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* m = tree->model();
        QTRY_COMPARE(m->rowCount(), 1);
        const QModelIndex group = m->index(0, 0);
        QTRY_COMPARE(m->data(m->index(0, 1, group), Qt::UserRole).toString(),
                     newPath);
        const QModelIndex thumb = m->index(0, 0, group);
        QVERIFY(m->data(thumb, Qt::DecorationRole).value<QIcon>().isNull());

        QImage img(8, 8, QImage::Format_RGB32);
        img.fill(Qt::red);
        // 旧目录路径迟到回投:索引无此路径 → 丢弃,不得误填新模型任何行。
        QVERIFY(QMetaObject::invokeMethod(loader, "ready",
                                          Q_ARG(QString, oldPath),
                                          Q_ARG(QImage, img)));
        QVERIFY(m->data(thumb, Qt::DecorationRole).value<QIcon>().isNull());
        // Process the zero-delay visible-request scheduler, then admit the
        // current path. No codec is running: this loader is a signal source.
        QCoreApplication::processEvents();
        // 新目录路径回投:路径索引命中 → 回填该行。
        QVERIFY(QMetaObject::invokeMethod(loader, "ready",
                                          Q_ARG(QString, newPath),
                                          Q_ARG(QImage, img)));
        QVERIFY(!m->data(thumb, Qt::DecorationRole).value<QIcon>().isNull());
    }

    void enterActivatesEntry() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("z.png"), 10, 10);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view; view.setModel(&model);
        view.resize(600, 400); view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        const QModelIndex group = tree->model()->index(0, 0);
        const QModelIndex c0 = tree->model()->index(0, 0, group);
        tree->setCurrentIndex(c0);
        QSignalSpy act(&view, &BrowseDetailsView::activated);
        QTest::keyClick(tree, Qt::Key_Return);
        QTRY_COMPARE(act.count(), 1);
        QCOMPARE(act.at(0).at(0).toString(), QDir(tmp.path()).absoluteFilePath("z.png"));
    }

    void currentChangedEmitsFocus() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("only.png"), 10, 10);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view; view.setModel(&model);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        const QModelIndex group = tree->model()->index(0, 0);
        const QModelIndex c0 = tree->model()->index(0, 0, group);
        QSignalSpy focus(&view, &BrowseDetailsView::focusEntryChanged);
        tree->setCurrentIndex(c0);   // 模拟键盘/程序化当前行变化（非鼠标点击）
        QTRY_COMPARE(focus.count(), 1);
        QCOMPARE(focus.at(0).at(0).toString(), QDir(tmp.path()).absoluteFilePath("only.png"));
    }

    void extendedSelectionEmitsAllRowsInModelOrder() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("a.png"), 10, 10);
        writePng(d.filePath("b.png"), 10, 10);
        writePng(d.filePath("c.png"), 10, 10);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        BrowseDetailsView view; view.setModel(&model);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        QCOMPARE(tree->selectionMode(), QAbstractItemView::ExtendedSelection);
        const QModelIndex group = tree->model()->index(0, 0);
        const QModelIndex a = tree->model()->index(0, 0, group);
        const QModelIndex c = tree->model()->index(2, 0, group);
        QSignalSpy selected(&view, &BrowseDetailsView::selectionChanged);
        tree->selectionModel()->select(
            c, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        tree->selectionModel()->select(
            a, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        QTRY_COMPARE(view.selectedPaths().size(), 2);
        QCOMPARE(view.selectedPaths(),
                 (QStringList{d.absoluteFilePath("a.png"),
                              d.absoluteFilePath("c.png")}));
        QVERIFY(selected.count() >= 2);
    }

    void contextMenuPreservesMultiSelectionAndSelectsNewRow() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("a.png"), 10, 10);
        writePng(d.filePath("b.png"), 10, 10);
        writePng(d.filePath("c.png"), 10, 10);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        BrowseDetailsView view; view.setModel(&model);
        view.resize(700, 480);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        const QModelIndex group = tree->model()->index(0, 0);
        const QModelIndex a = tree->model()->index(0, 0, group);
        const QModelIndex b = tree->model()->index(1, 0, group);
        const QModelIndex c = tree->model()->index(2, 0, group);
        const QString pa = d.absoluteFilePath("a.png");
        const QString pb = d.absoluteFilePath("b.png");
        const QString pc = d.absoluteFilePath("c.png");
        view.selectPaths({pa, pc}, pc);
        QSignalSpy menu(&view, &BrowseDetailsView::contextMenuRequested);

        QVERIFY(QMetaObject::invokeMethod(
            tree->viewport(), "customContextMenuRequested", Qt::DirectConnection,
            Q_ARG(QPoint, tree->visualRect(c).center())));
        QCOMPARE(view.selectedPaths(), (QStringList{pa, pc}));
        QCOMPARE(menu.count(), 1);

        QVERIFY(QMetaObject::invokeMethod(
            tree->viewport(), "customContextMenuRequested", Qt::DirectConnection,
            Q_ARG(QPoint, tree->visualRect(b).center())));
        QCOMPARE(view.selectedPaths(), QStringList{pb});
        QCOMPARE(menu.count(), 2);
        Q_UNUSED(a);
    }

    void focusReEmitsAfterReset() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("only.png"), 10, 10);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        BrowseDetailsView view; view.setModel(&model);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);

        QSignalSpy focus(&view, &BrowseDetailsView::focusEntryChanged);
        const QModelIndex g1 = tree->model()->index(0, 0);
        tree->setCurrentIndex(tree->model()->index(0, 0, g1));
        QTRY_COMPARE(focus.count(), 1);

        // 触发一次 reset(重新分组，不重扫)——only.png 仍在
        model.setGroupMode(BrowseModel::GroupMode::Date);
        // 终轮复核高1:reset 时须**广播**空焦点——静默清空会让宿主
        // 继续持旧目录文件,「删除」可误删上一目录的文件。
        QTRY_COMPARE(focus.count(), 2);
        QVERIFY(focus.at(1).at(0).toString().isEmpty());
        // 重建后重新选中同一条目：复位 m_lastFocusPath 后应再次发出焦点
        const QModelIndex g2 = tree->model()->index(0, 0);
        tree->setCurrentIndex(tree->model()->index(0, 0, g2));
        QTRY_COMPARE(focus.count(), 3);
        QCOMPARE(focus.at(2).at(0).toString(), QDir(tmp.path()).absoluteFilePath("only.png"));
    }

    // F27 片4:视频行契约——「尺寸」列初始「—」;旁表回补后经
    // entryMetaUpdated **局部**刷新为时长(不重建,持久索引存活);
    // 视频行不喂 WIC 图片 loader(必失败+空烧重试,Shell 路由留片5)。
    void videoRowDurationFromSideTableLocallyRefreshed() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("pic.png"), 10, 10);
        const QString vpath = d.absoluteFilePath("v.mp4");
        { QFile f(vpath); QVERIFY(f.open(QIODevice::WriteOnly)); f.write("x"); }

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        BrowseDetailsView view;
        auto* loader = new janus::ui::ThumbnailLoader(m_ctx->imageSources());
        view.setThumbnailLoader(loader);
        view.setModel(&model);
        view.resize(640, 480);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        auto* tree = view.findChild<QTreeView*>();
        QVERIFY(tree);
        auto* m = tree->model();
        QTRY_VERIFY(m->rowCount() >= 1);
        QModelIndex vDim, vType, vThumb, picThumb;
        for (int g = 0; g < m->rowCount(); ++g) {
            const QModelIndex group = m->index(g, 0);
            for (int r = 0; r < m->rowCount(group); ++r) {
                const QString p =
                    m->data(m->index(r, 1, group), Qt::UserRole).toString();
                if (p == vpath) {
                    vThumb = m->index(r, 0, group);
                    vType  = m->index(r, 2, group);
                    vDim   = m->index(r, 5, group);
                } else if (p.endsWith(QStringLiteral("pic.png"))) {
                    picThumb = m->index(r, 0, group);
                }
            }
        }
        QVERIFY(vDim.isValid() && picThumb.isValid());
        QCOMPARE(m->data(vType).toString(), QStringLiteral("MP4 视频"));   // 类型列写「扩展名 视频」
        QCOMPARE(m->data(vDim).toString(), QStringLiteral("—"));   // 未回补

        // 图片行正常回填;期间视频行不得进 WIC 管线(failed 无 v.mp4)。
        QSignalSpy failed(loader, &janus::ui::ThumbnailLoader::failed);
        QTRY_VERIFY_WITH_TIMEOUT(
            !m->data(picThumb, Qt::DecorationRole).value<QIcon>().isNull(),
            5000);
        QTest::qWait(200);   // 容假想的 mp4 失败回投到达
        for (int i = 0; i < failed.count(); ++i)
            QVERIFY2(failed.at(i).at(0).toString() != vpath, "video fed to WIC");

        // 旁表回补 → 局部刷新(QPersistentModelIndex 存活证明未重建)。
        const QPersistentModelIndex sticky(vDim);
        janus::core::VideoMeta meta;
        meta.valid = true;
        meta.durationMs = 74000;
        model.applyVideoMeta(vpath, meta);
        QTRY_COMPARE(m->data(vDim).toString(), QStringLiteral("1:14"));
        QVERIFY(sticky.isValid());   // rebuild 会 clear → 持久索引失效

        // 片2-4复核低3 回归:降级回补(valid 但时长未知)须刷回「—」,
        // 只增不清会与旁表单一真源漂移。
        janus::core::VideoMeta degraded;
        degraded.valid = true;
        degraded.durationMs = -1;
        model.applyVideoMeta(vpath, degraded);
        QTRY_COMPARE(m->data(vDim).toString(), QStringLiteral("—"));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(BrowseDetailsView, BrowseDetailsViewTest)
#include "BrowseDetailsViewTest.moc"
