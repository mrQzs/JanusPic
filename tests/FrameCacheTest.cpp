#include "janus/core/FrameCache.h"

#include <QtTest>
#include <QCoreApplication>
#include <QImage>

using namespace janus::core;

class FrameCacheTest : public QObject {
    Q_OBJECT
private slots:
    void putGetContainsClear();
    void evictsByByteCap();
    void skipsOversizedFrame();
    void setBudgetAdjustsLive();
};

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

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    FrameCacheTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "FrameCacheTest.moc"
