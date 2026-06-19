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

    void foldersAlwaysFirstAndNameSorted() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        QVERIFY(d.mkdir("zeta")); QVERIFY(d.mkdir("alpha"));
        writePng(d.filePath("img.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setSort(BrowseModel::SortMode::Name, false);
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.groupTitle(0), QStringLiteral("文件夹"));
        // 文件夹恒按名称升序，与图片排序无关
        QCOMPARE(m.entryAt(0, 0).name, QStringLiteral("alpha"));
        QCOMPARE(m.entryAt(0, 1).name, QStringLiteral("zeta"));
    }

    void nameSortDescendingImages() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("a.png"), 10, 10);
        writePng(d.filePath("c.png"), 10, 10);
        writePng(d.filePath("b.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setSort(BrowseModel::SortMode::Name, true);   // 降序
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        const int g = m.groupCount() - 1;   // 最后一组为图像
        QCOMPARE(m.groupTitle(g), QStringLiteral("图像"));
        QCOMPARE(m.entryAt(g, 0).name, QStringLiteral("c.png"));
        QCOMPARE(m.entryAt(g, 2).name, QStringLiteral("a.png"));
    }

    void dateGroupingBuckets() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("today.png"), 10, 10);
        writePng(d.filePath("old.png"), 10, 10);
        const QDateTime now = QDateTime::currentDateTime();
        QFile f1(d.filePath("today.png")); QVERIFY(f1.open(QIODevice::ReadWrite));
        f1.setFileTime(now, QFileDevice::FileModificationTime); f1.close();
        QFile f2(d.filePath("old.png")); QVERIFY(f2.open(QIODevice::ReadWrite));
        f2.setFileTime(now.addDays(-30), QFileDevice::FileModificationTime); f2.close();
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Date);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        // 至少出现「今天」与「更早」两个日期分组
        QStringList titles;
        for (int g = 0; g < m.groupCount(); ++g) titles << m.groupTitle(g);
        QVERIFY(titles.contains(QStringLiteral("今天")));
        QVERIFY(titles.contains(QStringLiteral("更早")));
    }

    void searchFiltersByName() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("harbour.png"), 10, 10);
        writePng(d.filePath("forest.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        m.setSearch(QStringLiteral("har"));   // 子串，大小写不敏感
        int shown = 0;
        for (int g = 0; g < m.groupCount(); ++g) shown += m.itemCount(g);
        QCOMPARE(shown, 1);   // 仅 harbour.png
    }

    void numericNameSort() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QDir d(tmp.path());
        writePng(d.filePath("img2.png"), 10, 10);
        writePng(d.filePath("img10.png"), 10, 10);
        writePng(d.filePath("img1.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setSort(BrowseModel::SortMode::Name, false);
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        const int g = m.groupCount() - 1;
        QCOMPARE(m.entryAt(g, 0).name, QStringLiteral("img1.png"));
        QCOMPARE(m.entryAt(g, 1).name, QStringLiteral("img2.png"));
        QCOMPARE(m.entryAt(g, 2).name, QStringLiteral("img10.png"));   // 数字感知：10 在 2 之后
    }

    void searchNoMatchGoesEmpty() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        writePng(QDir(tmp.path()).filePath("harbour.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setDirectory(tmp.path());
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        m.setSearch(QStringLiteral("zzz-no-match"));
        QCOMPARE(m.state(), BrowseModel::State::Empty);
        QCOMPARE(m.groupCount(), 0);
        m.setSearch(QString());   // 清空搜索 → 恢复 Ready
        QCOMPARE(m.state(), BrowseModel::State::Ready);
    }

    void rapidSwitchKeepsLastDirectory() {
        QTemporaryDir a, b; QVERIFY(a.isValid()); QVERIFY(b.isValid());
        writePng(QDir(a.path()).filePath("a.png"), 10, 10);
        writePng(QDir(b.path()).filePath("b1.png"), 10, 10);
        writePng(QDir(b.path()).filePath("b2.png"), 10, 10);
        BrowseModel m(m_ctx->imageSources());
        m.setGroupMode(BrowseModel::GroupMode::Name);
        m.setDirectory(a.path());
        m.setDirectory(b.path());   // 立刻切到 b，作废 a 的扫描
        QTRY_COMPARE(m.state(), BrowseModel::State::Ready);
        QCOMPARE(m.currentDir(), b.path());
        QCOMPARE(m.totalImages(), 2);   // b 的两张；a 的过期结果被丢弃
    }
};

QTEST_MAIN(BrowseModelTest)
#include "BrowseModelTest.moc"
