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

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    FrameCacheTest tc;
    return QTest::qExec(&tc, argc, argv);
}
#include "FrameCacheTest.moc"
