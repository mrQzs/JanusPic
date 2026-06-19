#include "BrowseModel.h"

#include "janus/core/CoreContext.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"

#include <QtTest/QtTest>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

using janus::ui::BrowseModel;

// 在临时目录写真实小 PNG + 子目录，作为可复用夹具。
static void writePng(const QString& path, int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::gray);
    QVERIFY2(img.save(path, "PNG"), qPrintable(path));
}

class BrowseModelTest : public QObject {
    Q_OBJECT
    janus::base::ConfigStore* m_cfg = nullptr;
    janus::core::CoreContext* m_ctx = nullptr;

private slots:
    void initTestCase() {
        m_cfg = new janus::base::ConfigStore(QStringLiteral("JanusPicTest"),
                                             QStringLiteral("BrowseModel"));
        m_ctx = new janus::core::CoreContext(&janus::base::Logger::instance(), m_cfg);
        m_ctx->registerBuiltinImageSources();
    }
    void cleanupTestCase() { delete m_ctx; delete m_cfg; }

    void scanListsFoldersAndImages() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir("sub1")); QVERIFY(d.mkdir("sub2"));
        writePng(d.filePath("a.png"), 40, 30);
        writePng(d.filePath("b.png"), 20, 20);
        QFile notes(d.filePath("notes.txt")); QVERIFY(notes.open(QIODevice::WriteOnly)); notes.write("x"); notes.close();

        BrowseModel m(m_ctx->imageSources());
        QSignalSpy spy(&m, &BrowseModel::reset);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QVERIFY(spy.count() >= 1);
        QCOMPARE(m.totalFolders(), 2);   // sub1, sub2
        QCOMPARE(m.totalImages(), 2);    // a.png, b.png — notes.txt excluded
    }

    void emptyFolderReportsEmpty() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Empty);
        QCOMPARE(m.totalFolders(), 0);
        QCOMPARE(m.totalImages(), 0);
    }

    void invalidDirReportsError() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());   // 存在的父目录下取一个未创建的子路径
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(QDir(tmp.path()).filePath("definitely-missing-subdir"));
        QTRY_COMPARE(m.state(), BrowseModel::State::Error);
    }

    void errorAfterSuccessClearsTotals() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        writePng(QDir(tmp.path()).filePath("only.png"), 12, 12);
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.totalImages(), 1);
        // 切到不存在目录 → Error，计数必须清零（不得保留上次扫描结果）
        m.setDirectory(QDir(tmp.path()).filePath("no-such-subdir"));
        QTRY_COMPARE(m.state(), BrowseModel::State::Error);
        QCOMPARE(m.totalImages(), 0);
        QCOMPARE(m.totalFolders(), 0);
    }
};

QTEST_MAIN(BrowseModelTest)
#include "BrowseModelTest.moc"
