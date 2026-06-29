// 品牌徽标:字标为 JanusPic、logo 方形且随字体自适应(1080p/4K 不写死像素)。

#include "BrandBadge.h"

#include <QtTest>

using janus::ui::BrandBadge;

class BrandBadgeTest : public QObject {
    Q_OBJECT
private slots:
    void wordmarkIsJanusPic();
    void logoSquareScalesWithFont();
};

void BrandBadgeTest::wordmarkIsJanusPic() {
    BrandBadge badge;
    QCOMPARE(badge.wordmark(), QStringLiteral("JanusPic"));
}

void BrandBadgeTest::logoSquareScalesWithFont() {
    BrandBadge badge;
    QFont small = badge.font(); small.setPointSize(8);  badge.setFont(small);
    const int s1 = badge.logoSide();
    QFont large = badge.font(); large.setPointSize(22); badge.setFont(large);
    const int s2 = badge.logoSide();
    QVERIFY(s1 > 0);
    QVERIFY2(s2 > s1, "logo 边长应随字号增大(自适应,非写死)");
}

QTEST_MAIN(BrandBadgeTest)
#include "BrandBadgeTest.moc"
