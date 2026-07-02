// 矢量图标库:已知 id 渲出非空像素、未知 id 空、颜色影响渲染结果、qbar 全套图标在册。

#include "IconRepository.h"

#include <QColor>
#include <QImage>
#include <QtTest>

using namespace janus::ui;

class IconRepositoryTest : public QObject {
    Q_OBJECT
private slots:
    void knownIdRendersNonEmpty();
    void unknownIdIsEmpty();
    void colorChangesPixels();
    void allQuickBarIconsPresent();
    void windowControlIconsPresent();
    void fullScreenBarIconsPresent();
    void zeroSizeIsEmpty();
};

void IconRepositoryTest::knownIdRendersNonEmpty() {
    const QPixmap pm = IconRepository::pixmap(QStringLiteral("open"), QColor(20, 20, 20), 18);
    QVERIFY(!pm.isNull());
    QCOMPARE(pm.deviceIndependentSize().toSize(), QSize(18, 18));   // 逻辑尺寸 18(2× 超采样)
    // 渲染出实际描边像素(非全透明)。
    const QImage img = pm.toImage();
    bool anyOpaque = false;
    for (int y = 0; y < img.height() && !anyOpaque; ++y)
        for (int x = 0; x < img.width(); ++x)
            if (qAlpha(img.pixel(x, y)) > 0) { anyOpaque = true; break; }
    QVERIFY(anyOpaque);
}

void IconRepositoryTest::unknownIdIsEmpty() {
    QVERIFY(!IconRepository::has(QStringLiteral("nope")));
    QVERIFY(IconRepository::pixmap(QStringLiteral("nope"), QColor(Qt::black), 18).isNull());
    QVERIFY(IconRepository::icon(QStringLiteral("nope"), QColor(Qt::black), 18).isNull());
}

void IconRepositoryTest::colorChangesPixels() {
    const QImage red  = IconRepository::pixmap(QStringLiteral("search"), QColor(220, 30, 30), 24).toImage();
    const QImage blue = IconRepository::pixmap(QStringLiteral("search"), QColor(30, 30, 220), 24).toImage();
    QVERIFY(!red.isNull() && !blue.isNull());
    QVERIFY(red != blue);                          // 描边色不同 → 像素不同
}

void IconRepositoryTest::allQuickBarIconsPresent() {
    for (const QString& id : {QStringLiteral("open"), QStringLiteral("prev"), QStringLiteral("next"),
                              QStringLiteral("fit"), QStringLiteral("actual"),
                              QStringLiteral("zoomIn"), QStringLiteral("zoomOut"),
                              QStringLiteral("rotateCw"), QStringLiteral("rotateCcw"),
                              QStringLiteral("search"), QStringLiteral("fullscreen"),
                              QStringLiteral("theme")}) {
        QVERIFY2(IconRepository::has(id), qPrintable(id));
    }
}

void IconRepositoryTest::windowControlIconsPresent() {
    for (const QString& id : {QStringLiteral("winMin"), QStringLiteral("winMax"),
                              QStringLiteral("winRestore"), QStringLiteral("winClose")})
        QVERIFY2(IconRepository::has(id), qPrintable(id));
}

void IconRepositoryTest::fullScreenBarIconsPresent() {
    // 全屏悬浮控制条:图像信息与退出全屏图标在册(其余复用 qbar 套)。
    for (const QString& id : {QStringLiteral("info"), QStringLiteral("fullscreenExit")})
        QVERIFY2(IconRepository::has(id), qPrintable(id));
}

void IconRepositoryTest::zeroSizeIsEmpty() {
    QVERIFY(IconRepository::pixmap(QStringLiteral("open"), QColor(Qt::black), 0).isNull());
}

QTEST_MAIN(IconRepositoryTest)
#include "IconRepositoryTest.moc"
