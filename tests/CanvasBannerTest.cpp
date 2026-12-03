#include "CanvasBanner.h"

#include <QCoreApplication>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QWidget>
#include <QtTest>

using janus::ui::CanvasBanner;

class CanvasBannerTest : public QObject {
    Q_OBJECT
private slots:
    void constructsHiddenAndNullParentSafe();
    void presentElidesLongPathAndSetsTooltip();
    void topInsetAndParentResizeReposition();
    void narrowParentClampsWidthTo240();
    void buttonsEmitSignalsAndDismissHides();
};

void CanvasBannerTest::constructsHiddenAndNullParentSafe() {
    CanvasBanner nullBanner(nullptr);
    QCOMPARE(nullBanner.objectName(), QStringLiteral("canvasBanner"));
    QVERIFY(!nullBanner.isVisible());
    nullBanner.setIconColor(QColor(0xff, 0xaa, 0x00));
    nullBanner.setTopInset(24);
    nullBanner.present(QStringLiteral("Removed"), QStringLiteral("C:/missing.png"));
    QVERIFY(nullBanner.isVisible());
    nullBanner.dismiss();
    QVERIFY(!nullBanner.isVisible());
}

void CanvasBannerTest::presentElidesLongPathAndSetsTooltip() {
    QWidget host;
    host.resize(600, 400);
    CanvasBanner banner(&host);
    QVERIFY(!banner.isVisibleTo(&host));

    const QString fullPath = QStringLiteral(
        "C:/Users/TestUser/Documents/VeryLongNestedDirectoryName/SubFolderAlpha/"
        "SubFolderBeta/extremely_long_image_filename_for_elision_check_0001.png");
    banner.present(QStringLiteral("源文件已被移除"), fullPath);

    QVERIFY(banner.isVisibleTo(&host));
    auto* iconLbl = banner.findChild<QLabel*>(QStringLiteral("canvasBannerIcon"));
    auto* textLbl = banner.findChild<QLabel*>(QStringLiteral("canvasBannerText"));
    auto* pathLbl = banner.findChild<QLabel*>(QStringLiteral("canvasBannerPath"));
    QVERIFY(iconLbl && textLbl && pathLbl);
    QVERIFY(!iconLbl->pixmap().isNull());
    QCOMPARE(textLbl->text(), QStringLiteral("源文件已被移除"));
    QCOMPARE(pathLbl->toolTip(), fullPath);
    QVERIFY(pathLbl->text().length() < fullPath.length());
}

void CanvasBannerTest::topInsetAndParentResizeReposition() {
    QWidget host;
    host.resize(800, 600);
    host.show();
    QVERIFY(QTest::qWaitForWindowExposed(&host));

    CanvasBanner banner(&host);
    banner.present(QStringLiteral("Warning"), QStringLiteral("D:/a.png"));
    QCOMPARE(banner.y(), 16);

    banner.setTopInset(40);
    QCOMPARE(banner.y(), 56);
    banner.setTopInset(40);  // no-op branch
    QCOMPARE(banner.y(), 56);

    host.resize(500, 400);
    QCoreApplication::processEvents();
    const int expectedX = (host.width() - banner.width()) / 2;
    QVERIFY2(qAbs(banner.x() - expectedX) <= 1,
             qPrintable(QStringLiteral("expected x~%1 got %2").arg(expectedX).arg(banner.x())));
    QCOMPARE(banner.y(), 56);
}

void CanvasBannerTest::narrowParentClampsWidthTo240() {
    QWidget host;
    host.resize(200, 300);
    CanvasBanner banner(&host);
    banner.present(QStringLiteral("Narrow"), QStringLiteral("C:/img.png"));
    QVERIFY(banner.width() >= 240);
}

void CanvasBannerTest::buttonsEmitSignalsAndDismissHides() {
    QWidget host;
    host.resize(800, 600);
    CanvasBanner banner(&host);
    banner.present(QStringLiteral("Missing"), QStringLiteral("C:/img.png"));

    auto* sec = banner.findChild<QPushButton*>(QStringLiteral("canvasBannerSecondary"));
    auto* pri = banner.findChild<QPushButton*>(QStringLiteral("canvasBannerPrimary"));
    QVERIFY(sec && pri);
    QVERIFY(pri->isDefault());

    QSignalSpy secSpy(&banner, &CanvasBanner::secondaryTriggered);
    QSignalSpy priSpy(&banner, &CanvasBanner::primaryTriggered);
    sec->click();
    pri->click();
    QCOMPARE(secSpy.count(), 1);
    QCOMPARE(priSpy.count(), 1);

    banner.dismiss();
    QVERIFY(!banner.isVisibleTo(&host));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(CanvasBanner, CanvasBannerTest)
#include "CanvasBannerTest.moc"
