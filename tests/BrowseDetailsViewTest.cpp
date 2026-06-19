#include "BrowseDetailsView.h"
#include "BrowseModel.h"
#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QModelIndex>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeView>

using janus::ui::BrowseModel;
using janus::ui::BrowseDetailsView;

static void writePng(const QString& p, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray); img.save(p, "PNG");
}

class BrowseDetailsViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg=nullptr; janus::core::CoreContext* m_ctx=nullptr;
private slots:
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
        const QModelIndex c0 = m->index(0, 0, group);                 // 条目 col0
        const QString path = m->data(c0, Qt::UserRole).toString();
        QVERIFY(!path.isEmpty());
        QCOMPARE(path, QDir(tmp.path()).absoluteFilePath("only.png"));
        // 尺寸列(col4)应为 "10×10"
        const QModelIndex cDim = m->index(0, 4, group);
        QCOMPARE(m->data(cDim).toString(), QStringLiteral("10×10"));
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
        // 重建后重新选中同一条目：复位 m_lastFocusPath 后应再次发出焦点
        const QModelIndex g2 = tree->model()->index(0, 0);
        tree->setCurrentIndex(tree->model()->index(0, 0, g2));
        QTRY_COMPARE(focus.count(), 2);
        QCOMPARE(focus.at(1).at(0).toString(), QDir(tmp.path()).absoluteFilePath("only.png"));
    }
};

QTEST_MAIN(BrowseDetailsViewTest)
#include "BrowseDetailsViewTest.moc"
