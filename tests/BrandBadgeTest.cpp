// 品牌徽标:字标为 JanusPic、logo 方形且随字体自适应(1080p/4K 不写死像素)、
// logo 渲染品牌图片(左青右品红,资源 :/janus/brand/logo.png)。

#include "BrandBadge.h"

#include <QLabel>
#include <QtTest>

using janus::ui::BrandBadge;

namespace {

// 像素是否接近品牌色(容差覆盖缩放插值与图片色差)
bool nearColor(QRgb px, QRgb want, int tol = 28) {
    return qAlpha(px) > 200
        && qAbs(qRed(px) - qRed(want)) <= tol
        && qAbs(qGreen(px) - qGreen(want)) <= tol
        && qAbs(qBlue(px) - qBlue(want)) <= tol;
}

}  // namespace

class BrandBadgeTest : public QObject {
    Q_OBJECT
private slots:
    void wordmarkIsJanusPic();
    void wordmarkWhiteOnGradientBar();
    void logoSquareScalesWithFont();
    void logoShowsBrandImage();
    void dprChangeRerendersLogo();
};

void BrandBadgeTest::wordmarkIsJanusPic() {
    BrandBadge badge;
    QCOMPARE(badge.wordmark(), QStringLiteral("JanusPic"));
}

// app.html 渐变顶栏:字标 Janus|Pic 恒白(.wordmark{color:#fff}),不随明暗主题。
void BrandBadgeTest::wordmarkWhiteOnGradientBar() {
    BrandBadge badge;
    auto* j = badge.findChild<QLabel*>(QStringLiteral("brandJanus"));
    auto* p = badge.findChild<QLabel*>(QStringLiteral("brandPic"));
    QVERIFY(j && p);
    QVERIFY2(j->styleSheet().contains(QStringLiteral("color:#fff")),
             "Janus 字标应恒白(渐变顶栏)");
    QVERIFY2(p->styleSheet().contains(QStringLiteral("color:#fff")),
             "Pic 字标应恒白(渐变顶栏)");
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

void BrandBadgeTest::logoShowsBrandImage() {
    BrandBadge badge;
    QVERIFY2(!badge.logoPixmap().isNull(), "logo 应加载品牌图片资源");

    badge.resize(badge.sizeHint());
    const QImage img = badge.grab().toImage();
    // 品牌双色为跨主题恒定标识:图中应同时出现青(左半)与品红(右半)。
    const QRgb cyan = qRgb(0x22, 0xd3, 0xee);
    const QRgb magenta = qRgb(0xe8, 0x79, 0xf9);
    qint64 cyanSumX = 0, magentaSumX = 0;
    int cyanN = 0, magentaN = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = img.pixel(x, y);
            if (nearColor(px, cyan))    { cyanSumX += x;    ++cyanN; }
            if (nearColor(px, magenta)) { magentaSumX += x; ++magentaN; }
        }
    }
    QVERIFY2(cyanN > 0, "徽标中应有品牌青像素");
    QVERIFY2(magentaN > 0, "徽标中应有品牌品红像素");
    QVERIFY2(cyanSumX / cyanN < magentaSumX / magentaN,
             "青应在左、品红在右(Janus 一体两面)");
}

// F16/P58 回归:DevicePixelRatioChange 不经 changeEvent 派发(QWidget::event
// 内部消化后 break),原挂 changeEvent 是死代码;须在 event() 拦截重渲 logo。
// 清空 logo 位图后发事件,验证被重渲回填(若无 event() 拦截则保持为空 → 失败)。
void BrandBadgeTest::dprChangeRerendersLogo() {
    BrandBadge badge;
    QVERIFY(!badge.logoPixmap().isNull());
    auto* logo = badge.findChild<QLabel*>(QStringLiteral("brandLogo"));
    QVERIFY(logo);
    logo->setPixmap(QPixmap());                 // 清空,验证事件确会重渲回填
    QVERIFY(badge.logoPixmap().isNull());
    QEvent ev(QEvent::DevicePixelRatioChange);
    QCoreApplication::sendEvent(&badge, &ev);
    QVERIFY2(!badge.logoPixmap().isNull(),
             "DevicePixelRatioChange 应经 event() 重渲 logo(F16/P58)");
}

QTEST_MAIN(BrandBadgeTest)
#include "BrandBadgeTest.moc"
