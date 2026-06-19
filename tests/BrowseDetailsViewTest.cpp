#include "BrowseDetailsView.h"
#include "BrowseModel.h"
#include "janus/core/CoreContext.h"
#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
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
};

QTEST_MAIN(BrowseDetailsViewTest)
#include "BrowseDetailsViewTest.moc"
