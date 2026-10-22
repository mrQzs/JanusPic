// 品牌徽标(B2-12):字标 JanusPic + 次要字「双映」、徽标方形且随字体自适应
// (1080p/4K 不写死像素)、扁平 Logo(左青右绯,资源 :/janus/brand/logo.png)
// 垫在中性圆底上(金属栏上同色瓣只有 1.4–1.9:1)。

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
    void wordmarkAndSubtitleTakeColorsFromTheme();
    void logoSquareScalesWithFont();
    void logoShowsBrandImage();
    void logoSitsOnNeutralDiscFromTheme();
    void dprChangeRerendersLogo();
    void englishSubNameMatchingWordmarkIsHidden();
};

void BrandBadgeTest::wordmarkIsJanusPic() {
    BrandBadge badge;
    QCOMPARE(badge.wordmark(), QStringLiteral("JanusPic"));
}

// 字标与次要字的颜色由全局 QSS 按主题给(bar.ink / bar.ink2),控件不写死颜色。
// 英文名 "Janus Pic"(用户 2026-10-22):与字标 JanusPic 只差空格 / 大小写时不重复显示。
void BrandBadgeTest::englishSubNameMatchingWordmarkIsHidden() {
    QCOMPARE(BrandBadge::subNameFor(QStringLiteral("双映")), QStringLiteral("双映"));
    QVERIFY(BrandBadge::subNameFor(QStringLiteral("Janus Pic")).isEmpty());
    QVERIFY(BrandBadge::subNameFor(QStringLiteral("janus pic")).isEmpty());
    QCOMPARE(BrandBadge::subNameFor(QStringLiteral("Two Faces")), QStringLiteral("Two Faces"));
}

void BrandBadgeTest::wordmarkAndSubtitleTakeColorsFromTheme() {
    BrandBadge badge;
    auto* j = badge.findChild<QLabel*>(QStringLiteral("brandJanus"));
    auto* sub = badge.findChild<QLabel*>(QStringLiteral("brandSub"));
    QVERIFY(j && sub);
    QCOMPARE(j->text(), QStringLiteral("JanusPic"));
    QCOMPARE(badge.subtitle(), QStringLiteral("双映"));
    QVERIFY2(!j->styleSheet().contains(QStringLiteral("color")),
             "字标不得写死颜色(随金属栏墨色)");
    QVERIFY2(!sub->styleSheet().contains(QStringLiteral("color")),
             "次要字不得写死颜色(随金属栏次要墨色)");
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
    // 色值取自 Logo/Logo.png 实测众数(2026-07 换标:#14a3d2 / #d0307c)。
    const QRgb cyan = qRgb(0x14, 0xa3, 0xd2);
    const QRgb magenta = qRgb(0xd0, 0x30, 0x7c);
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

// logo.png 的中缝/内孔是透明像素:垫中性圆底(绿白白、红黑近黑)。取内孔带
// (距心约 0.3R,PNG 该处 alpha=0)采样,应为不透明的圆底色;换主题色即重渲。
void BrandBadgeTest::logoSitsOnNeutralDiscFromTheme() {
    BrandBadge badge;
    const auto holeColor = [&badge] {
        const QImage img = badge.logoPixmap().toImage()
                               .convertToFormat(QImage::Format_ARGB32);
        const int cx = img.width() / 2, cy = img.height() / 2;
        return img.pixel(cx + int(img.width() * 0.15), cy);   // 内孔带
    };
    QRgb gap = holeColor();
    QVERIFY2(qAlpha(gap) == 255, "logo 内孔应有中性圆底");
    QVERIFY2(nearColor(gap, qRgb(255, 255, 255), 12), "绿白默认白色圆底");
    badge.setBadgeColors(QColor(0x0a, 0x0a, 0x0b), QColor(255, 255, 255, 64));
    QCOMPARE(badge.discColor(), QColor(0x0a, 0x0a, 0x0b));
    gap = holeColor();
    QVERIFY2(nearColor(gap, qRgb(0x0a, 0x0a, 0x0b), 12), "红黑近黑圆底");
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
