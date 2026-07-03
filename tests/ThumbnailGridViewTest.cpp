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
    void entryPathAtHitTest() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        for (int i = 0; i < 4; ++i) writePng(d.filePath(QStringLiteral("h%1.png").arg(i)), 16, 16);
        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        ThumbnailGridView view; view.setLoader(m_loader); view.setModel(&model);
        view.resize(800, 600);
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);
        // 首格中心(默认 cellSize 168,pad 22,header 34,未滚动)→ 命中第 0 个条目
        const QString first = view.entryPathAt(QPoint(22 + 80, 34 + 80));
        QVERIFY(!first.isEmpty());
        QCOMPARE(first, model.entryAt(0, 0).path);
        // 分组标题区(y < kHeaderH)→ 无命中
        QVERIFY(view.entryPathAt(QPoint(22 + 80, 10)).isEmpty());
        // 左边距(x < kPad)→ 无命中
        QVERIFY(view.entryPathAt(QPoint(5, 34 + 80)).isEmpty());
        // 远超右侧列范围 → 无命中
        QVERIFY(view.entryPathAt(QPoint(100000, 34 + 80)).isEmpty());
    }

    // 设计滑杆上限 260:setCellSize 不再被旧 248 上限截断(Codex review 高级项)。
    void cellSize260Effective() {
        janus::ui::ThumbnailGridView view;
        view.setCellSize(260);
        QCOMPARE(view.cellSizeForTest(), 260);
        view.setCellSize(500);
        QCOMPARE(view.cellSizeForTest(), 260);   // 上限夹取
        view.setCellSize(60);
        QCOMPARE(view.cellSizeForTest(), 120);   // 下限夹取
    }

    // B1 star 收藏角标:注入收藏集后,收藏单元右上渲出琥珀星,未收藏格无;
    // 清空集合星移除。
    void starBadgeRendersForStarredPaths() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        const QString starred = d.filePath(QStringLiteral("a-star.png"));
        const QString plain   = d.filePath(QStringLiteral("b-plain.png"));
        writePng(starred, 24, 24);
        writePng(plain, 24, 24);

        BrowseModel model(m_ctx->imageSources());
        model.setGroupMode(BrowseModel::GroupMode::Name);
        model.setSort(BrowseModel::SortMode::Name, false);
        ThumbnailGridView view;
        view.setLoader(m_loader);
        view.setModel(&model);
        view.resize(800, 600);
        view.show();
        model.setDirectory(tmp.path());
        QTRY_COMPARE(model.state(), BrowseModel::State::Ready);

        view.setStarredPaths({starred});
        QVERIFY(view.isStarredForTest(starred));
        QVERIFY(!view.isStarredForTest(plain));

        const auto renderShot = [&view] {
            QImage shot(view.viewport()->size(), QImage::Format_ARGB32);
            shot.fill(Qt::white);
            view.viewport()->render(&shot);
            return shot;
        };
        const auto hasAmber = [](const QImage& shot, const QRect& r) {
            for (int y = r.top(); y <= r.bottom(); ++y)
                for (int x = r.left(); x <= r.right(); ++x) {
                    if (!shot.rect().contains(x, y)) continue;
                    const QColor c = shot.pixelColor(x, y);
                    if (c.red() > 200 && c.green() > 130 && c.blue() < 110)
                        return true;
                }
            return false;
        };
        // 默认 cellSize 168、pad 22、header 34、gap 14:
        // 格 0 缩略区右上 44px 见方;格 1 同理向右平移一格。
        const QRect cell0TopRight(22 + 168 - 44, 34 + 2, 44, 44);
        const QRect cell1TopRight(22 + 168 + 14 + 168 - 44, 34 + 2, 44, 44);
        const QImage shot = renderShot();
        QVERIFY(hasAmber(shot, cell0TopRight));    // a-star.png(名称升序第 0 格)
        QVERIFY(!hasAmber(shot, cell1TopRight));   // b-plain.png 无星

        view.setStarredPaths({});                  // 清空:星移除
        QVERIFY(!hasAmber(renderShot(), cell0TopRight));
    }
};

QTEST_MAIN(ThumbnailGridViewTest)
#include "ThumbnailGridViewTest.moc"
