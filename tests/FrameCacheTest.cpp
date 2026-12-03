#include "janus/core/FrameCache.h"

#include <QtTest>
#include <QCoreApplication>
#include <QImage>

using namespace janus::core;

class FrameCacheTest : public QObject {
    Q_OBJECT
private slots:
    void putGetContainsClear();
    void entryCarriesStampMetadata();   // R1/T4.3:FrameEntry 元数据随条目
    void evictsByByteCap();
    void skipsOversizedFrame();
    void setBudgetAdjustsLive();
    void entryCarriesPageCount();       // T8.1:pageCount 随条目(cache-hit 恢复页数)
    void removeByPrefixClearsPagesOnly();   // T8.1:清全页不误伤相似路径
    void usageAndBudgetBytesReadable();     // 片9:用量条数据源
};

// 片9 缓存用量条:usedBytes/budgetBytes 只读快照——QCache 以 KB 记账,
// 换算回字节;单条目成本 KB 下取整,显示口径 ≤ 真实占用(量级正确)。
void FrameCacheTest::usageAndBudgetBytesReadable() {
    FrameCache c(1024 * 1024, 512 * 1024);      // 1MB 预算
    QCOMPARE(c.budgetBytes(), qint64(1024) * 1024);
    QCOMPARE(c.usedBytes(), qint64(0));

    QImage img(100, 100, QImage::Format_ARGB32);   // 40000B → 39KB 记账
    img.fill(Qt::red);
    c.put(QStringLiteral("a"), img);
    QVERIFY(c.usedBytes() > 0);
    QVERIFY(c.usedBytes() <= img.sizeInBytes());
    QVERIFY(c.usedBytes() >= img.sizeInBytes() - 1024);   // KB 粒度误差内

    c.clear();
    QCOMPARE(c.usedBytes(), qint64(0));
    c.setBudget(2LL * 1024 * 1024, 512 * 1024);
    QCOMPARE(c.budgetBytes(), qint64(2) * 1024 * 1024);
}

// T8.1:FrameEntry.pageCount 随条目存取——cache-hit 路径(prefetch→open/
// 重开)从条目恢复 m_pageCount(设计门二审高2)。默认 1 向后兼容。
void FrameCacheTest::entryCarriesPageCount() {
    FrameCache c;
    QImage img(8, 8, QImage::Format_ARGB32);
    img.fill(Qt::gray);

    FrameEntry e;
    e.image = img;
    e.pageCount = 5;
    c.put(QStringLiteral("mp"), e);
    QCOMPARE(c.entry(QStringLiteral("mp")).pageCount, 5);

    c.put(QStringLiteral("plain"), img);   // 便捷重载:默认 1
    QCOMPARE(c.entry(QStringLiteral("plain")).pageCount, 1);
}

// T8.1:removeByPrefix 清「裸 path + path\n#page:*」全部条目;相似路径
// (a.tif vs a.tiff)不互清——\n 分隔符是 Windows 路径非法字符,前缀匹配
// 必须含分隔符本身防误伤。
void FrameCacheTest::removeByPrefixClearsPagesOnly() {
    FrameCache c;
    QImage img(8, 8, QImage::Format_ARGB32);
    img.fill(Qt::white);

    const QString base  = QStringLiteral("D:/x/a.tif");
    const QString page1 = base + QLatin1String("\n#page:1");
    const QString page2 = base + QLatin1String("\n#page:2");
    const QString sibling = QStringLiteral("D:/x/a.tiff");   // 相似路径
    const QString sibPage = sibling + QLatin1String("\n#page:1");
    for (const QString& k : {base, page1, page2, sibling, sibPage})
        c.put(k, img);

    c.removeByPrefix(base);
    QVERIFY(!c.contains(base));
    QVERIFY(!c.contains(page1));
    QVERIFY(!c.contains(page2));
    QVERIFY(c.contains(sibling));    // 不误伤 a.tiff
    QVERIFY(c.contains(sibPage));
}

// R1/T4.3:条目级元数据(stamp/全尺寸标记)随 LRU 淘汰/覆盖自动一致——
// 替代独立 side-map(Codex 设计门中级项)。便捷 QImage 重载语义不变。
void FrameCacheTest::entryCarriesStampMetadata() {
    FrameCache c;
    QImage img(10, 10, QImage::Format_ARGB32);
    img.fill(Qt::cyan);

    FrameEntry e;
    e.image = img;
    e.mtimeMs = 12345;
    e.fileSize = 678;
    e.fullSize = QSize(100, 100);
    e.downscaled = true;
    c.put(QStringLiteral("a"), e);

    const FrameEntry got = c.entry(QStringLiteral("a"));
    QCOMPARE(got.image.size(), QSize(10, 10));
    QCOMPARE(got.mtimeMs, qint64(12345));
    QCOMPARE(got.fileSize, qint64(678));
    QCOMPARE(got.fullSize, QSize(100, 100));
    QVERIFY(got.downscaled);

    // miss:空 entry(image null,哨兵 stamp)
    const FrameEntry miss = c.entry(QStringLiteral("nope"));
    QVERIFY(miss.image.isNull());
    QCOMPARE(miss.mtimeMs, qint64(-1));

    // 便捷重载往返:put(QImage) 的 entry 无 stamp(哨兵)
    c.put(QStringLiteral("b"), img);
    QCOMPARE(c.entry(QStringLiteral("b")).mtimeMs, qint64(-1));
    QCOMPARE(c.get(QStringLiteral("b")).size(), QSize(10, 10));
}

void FrameCacheTest::putGetContainsClear() {
    FrameCache c;
    QVERIFY(!c.contains(QStringLiteral("a")));
    QVERIFY(c.get(QStringLiteral("a")).isNull());

    QImage img(10, 10, QImage::Format_RGB32);
    img.fill(Qt::red);
    c.put(QStringLiteral("a"), img);
    QVERIFY(c.contains(QStringLiteral("a")));
    QCOMPARE(c.get(QStringLiteral("a")).size(), QSize(10, 10));

    c.clear();
    QVERIFY(!c.contains(QStringLiteral("a")));
}

void FrameCacheTest::evictsByByteCap() {
    FrameCache c(1024 * 1024);   // 1MB 上限
    for (int i = 0; i < 10; ++i) {
        QImage im(320, 320, QImage::Format_ARGB32);  // ~0.4MB/张
        im.fill(Qt::blue);
        c.put(QString::number(i), im);
    }
    int present = 0;
    for (int i = 0; i < 10; ++i)
        if (c.contains(QString::number(i))) ++present;
    QVERIFY(present < 10);   // 触发淘汰
    QVERIFY(present >= 1);
}

void FrameCacheTest::skipsOversizedFrame() {
    FrameCache c(256LL * 1024 * 1024, 1024 * 1024);   // 单帧上限 1MB
    QImage big(800, 800, QImage::Format_ARGB32);      // ~2.56MB > 1MB
    big.fill(Qt::green);
    c.put(QStringLiteral("big"), big);
    QVERIFY(!c.contains(QStringLiteral("big")));       // 过大未缓存

    QImage small(100, 100, QImage::Format_ARGB32);     // ~40KB
    small.fill(Qt::green);
    c.put(QStringLiteral("small"), small);
    QVERIFY(c.contains(QStringLiteral("small")));
}

void FrameCacheTest::setBudgetAdjustsLive() {
    FrameCache c(256LL * 1024 * 1024, 128LL * 1024 * 1024);
    QImage im(320, 320, QImage::Format_ARGB32);   // ~0.4MB
    im.fill(Qt::blue);
    for (int i = 0; i < 5; ++i) c.put(QString::number(i), im);

    int present = 0;
    for (int i = 0; i < 5; ++i) if (c.contains(QString::number(i))) ++present;
    QCOMPARE(present, 5);                       // 256MB 容得下 5 张

    c.setBudget(1024 * 1024, 128LL * 1024 * 1024);   // 总预算降到 1MB -> 触发淘汰
    present = 0;
    for (int i = 0; i < 5; ++i) if (c.contains(QString::number(i))) ++present;
    QVERIFY(present < 5);

    c.setBudget(256LL * 1024 * 1024, 256 * 1024);     // 单图上限 256KB
    c.put(QStringLiteral("big"), im);                 // ~0.4MB > 256KB -> 不缓存
    QVERIFY(!c.contains(QStringLiteral("big")));

    // setBudget 立即清空旧缓存（含已缓存但超过新单图上限者）
    c.setBudget(256LL * 1024 * 1024, 128LL * 1024 * 1024);
    c.put(QStringLiteral("keep"), im);
    QVERIFY(c.contains(QStringLiteral("keep")));
    c.setBudget(256LL * 1024 * 1024, 256 * 1024);
    QVERIFY(!c.contains(QStringLiteral("keep")));      // 旧条目被清
}

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(FrameCache) {
    QCoreApplication app(argc, argv);
    FrameCacheTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "FrameCacheTest.moc"
