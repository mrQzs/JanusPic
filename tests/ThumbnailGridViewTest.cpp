#include "ThumbnailGridView.h"
#include "BrowseModel.h"

#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "ThumbnailLoader.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QScrollBar>
#include <QTemporaryDir>

using janus::ui::BrowseModel;
using janus::ui::ThumbnailGridView;

static void writePng(const QString& p, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32); img.fill(Qt::gray);
    QVERIFY2(img.save(p, "PNG"), qPrintable(p));
}

class ThumbnailGridViewTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;
    janus::ui::ThumbnailLoader* m_loader = nullptr;
private slots:
    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"), QStringLiteral("Grid"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
        m_loader = new janus::ui::ThumbnailLoader(m_ctx->imageSources());
    }
    void cleanupTestCase() { delete m_loader; delete m_ctx; delete m_cfg; }

    void contentHeightGrowsWithItems() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 12; ++i) writePng(d.filePath(QStringLiteral("i%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        QVERIFY(view.contentHeight() > 0);
        QVERIFY(view.verticalScrollBar()->maximum() >= 0);
    }
    void columnsFollowWidthAndCellSize() {
        BrowseModel model(m_ctx->imageSources());
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(640, 400);
        view.setCellSize(100);
        const int c1 = view.columnsForTest();
        view.setCellSize(200);
        const int c2 = view.columnsForTest();
        QVERIFY2(c1 >= 4, qPrintable(QString::number(c1)));   // 100px 单元 → 多列
        QVERIFY(c2 >= 1);
        QVERIFY2(c2 < c1, qPrintable(QStringLiteral("c1=%1 c2=%2").arg(c1).arg(c2)));  // 更大单元 → 更少列
    }
    void visibleCellsRequestThumbnails() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 6; ++i) writePng(d.filePath(QStringLiteral("p%1.png").arg(i)), 24, 24);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        // 触发一次绘制以发起可视单元的缩略图请求
        view.viewport()->repaint();
        QTRY_VERIFY(view.cachedThumbnailCountForTest() >= 1);
    }
    void offscreenCellsNotRequested() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 100; ++i) writePng(d.filePath(QStringLiteral("g%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(600, 400);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        view.viewport()->repaint();
        // 至少有可视单元被请求…
        QTRY_VERIFY(view.cachedThumbnailCountForTest() >= 1);
        // …但虚拟化保证远不会请求全部 100 张(仅可视行)。
        QVERIFY2(view.cachedThumbnailCountForTest() < 50,
                 qPrintable(QStringLiteral("cached=%1").arg(view.cachedThumbnailCountForTest())));
    }
    void selectByPathUpdatesFocusAndSignals() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("only.png"), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view; view.setLoader(m_loader); view.setModel(&model);
        view.resize(600, 400);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        const QString p = QDir(tmp.path()).absoluteFilePath("only.png");
        QSignalSpy focus(&view, &ThumbnailGridView::focusEntryChanged);
        QSignalSpy act(&view, &ThumbnailGridView::activated);
        view.selectByPath(p);
        QCOMPARE(view.focusPath(), p);
        QCOMPARE(focus.count(), 1);
        view.activateFocused();
        QCOMPARE(act.count(), 1);
        QCOMPARE(act.at(0).at(0).toString(), p);
    }
};

QTEST_MAIN(ThumbnailGridViewTest)
#include "ThumbnailGridViewTest.moc"
