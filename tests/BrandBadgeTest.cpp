// 品牌徽标(B2-12):字标 JanusPic + 次要字「双映」、徽标方形且随字体自适应
// (1080p/4K 不写死像素)、扁平 Logo(左青右绯,资源 :/janus/brand/logo.png)
// 垫在中性圆底上(金属栏上同色瓣只有 1.4–1.9:1)。

#include "BrandBadge.h"

#include <QLabel>
#include <QtTest>

#include <limits>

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
    void wordmarkTakesColorFromThemeWithoutSubName();
    void logoSquareScalesWithFont();
    void logoShowsBrandImage();
    void logoSitsOnNeutralDiscFromTheme();
    void dprChangeRerendersLogo();
    void englishSubNameMatchingWordmarkIsHidden();
    void composeBadgeHandlesDegenerateSideAndDpr();
    void darkMedallionRendersChampagneGoldBezel();
};

void BrandBadgeTest::wordmarkIsJanusPic() {
    BrandBadge badge;
    QCOMPARE(badge.wordmark(), QStringLiteral("JanusPic"));
}

// 英文名 "Janus Pic"(用户 2026-10-22):与字标 JanusPic 只差空格 / 大小写时不重复显示。
void BrandBadgeTest::englishSubNameMatchingWordmarkIsHidden() {
    QCOMPARE(BrandBadge::subNameFor(QStringLiteral("双映")), QStringLiteral("双映"));
    QVERIFY(BrandBadge::subNameFor(QStringLiteral("Janus Pic")).isEmpty());
    QVERIFY(BrandBadge::subNameFor(QStringLiteral("janus pic")).isEmpty());
    QCOMPARE(BrandBadge::subNameFor(QStringLiteral("Two Faces")), QStringLiteral("Two Faces"));
}

// 字标颜色由全局 QSS 按主题给(bar.ink),控件不写死颜色。
void BrandBadgeTest::wordmarkTakesColorFromThemeWithoutSubName() {
    BrandBadge badge;
    auto* j = badge.findChild<QLabel*>(QStringLiteral("brandJanus"));
    QVERIFY(j);
    QCOMPARE(j->text(), QStringLiteral("JanusPic"));
    // 标题栏只放字标,不带中文副名「双映」(用户 2026-10-22)。
    QVERIFY(!badge.findChild<QLabel*>(QStringLiteral("brandSub")));
    QVERIFY2(!j->styleSheet().contains(QStringLiteral("color")),
             "字标不得写死颜色(随金属栏墨色)");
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
    // 品牌双色为跨主题恒定标识:图中应同时出现青(左半)与绯(右半)。金属版
    // 是拉丝渐变(无单一众数色),按色族判:青 = 蓝绿高红低,绯 = 红高绿低。
    qint64 cyanSumX = 0, magentaSumX = 0;
    int cyanN = 0, magentaN = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = img.pixel(x, y);
            const int r = qRed(px), g = qGreen(px), b = qBlue(px);
            if (b > 150 && g > 100 && r < 100)    { cyanSumX += x;    ++cyanN; }
            if (r > 150 && g < 80 && b > 60)      { magentaSumX += x; ++magentaN; }
        }
    }
    QVERIFY2(cyanN > 0, "徽标中应有品牌青像素");
    QVERIFY2(magentaN > 0, "徽标中应有品牌品红像素");
    QVERIFY2(cyanSumX / cyanN < magentaSumX / magentaN,
             "青应在左、品红在右(Janus 一体两面)");
}

// logo-metal.png 的中缝/内孔是透明像素:垫中性圆底(绿白白、红黑近黑)。按实际内缩
// 后的 logo 区域取右内孔中心(源图 0.656, 0.477 处有 50×50 透明空心,避免小字号
// 如 Windows Server 2022 offscreen 的 20/22px 徽标上整除偏移采到瓣边);换主题色即重渲。
void BrandBadgeTest::logoSitsOnNeutralDiscFromTheme() {
    const auto holeColor = [](const QPixmap& pix) {
        const QImage img = pix.toImage().convertToFormat(QImage::Format_ARGB32);
        const qreal dpr = pix.devicePixelRatio();
        const qreal d = img.width() - 2.0 * dpr;
        const qreal logoPx = qMax(1.0, d - 2.0 * dpr);
        const int hx = int((img.width() - logoPx) / 2.0 + logoPx * 0.656);
        const int hy = int(0.4 * dpr + (d - logoPx) / 2.0 + logoPx * 0.477);
        return img.pixel(hx, hy);   // 右侧内孔中心
    };

    BrandBadge badge;
    QCOMPARE(badge.discColor(), QColor(255, 255, 255));
    QRgb gap = holeColor(badge.logoPixmap());
    QVERIFY2(qAlpha(gap) == 255, "logo 内孔应有中性圆底");
    QVERIFY2(nearColor(gap, qRgb(255, 255, 255), 16), "绿白默认白色圆底");
    badge.setBadgeColors(QColor(0x0a, 0x0a, 0x0b), QColor(255, 255, 255, 64));
    QCOMPARE(badge.discColor(), QColor(0x0a, 0x0a, 0x0b));
    gap = holeColor(badge.logoPixmap());
    QVERIFY2(nearColor(gap, qRgb(0x0a, 0x0a, 0x0b), 16), "红黑近黑圆底");

    // 显式回归 20/22/26px 三个典型标题栏徽标尺寸(覆盖 Server 2022 offscreen 与桌面端)
    for (int side : {20, 22, 26}) {
        const QRgb lightGap = holeColor(
            BrandBadge::composeBadge(side, 1.0, Qt::white, QColor(0x06, 0x22, 0x2B, 46)));
        QVERIFY2(qAlpha(lightGap) == 255 && nearColor(lightGap, qRgb(255, 255, 255), 12),
                 "紧凑尺寸下白圆底内孔仍应清晰可见");
        const QRgb darkGap = holeColor(
            BrandBadge::composeBadge(side, 1.0, QColor(0x0a, 0x0a, 0x0b), QColor(255, 255, 255, 64)));
        QVERIFY2(qAlpha(darkGap) == 255 && nearColor(darkGap, qRgb(0x0a, 0x0a, 0x0b), 12),
                 "紧凑尺寸下暗圆底内孔仍应清晰可见");
    }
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

void BrandBadgeTest::composeBadgeHandlesDegenerateSideAndDpr() {
    const QColor disc(0x0a, 0x0a, 0x0b);
    const QColor ring(0xce, 0x9f, 0x58, 240);
    for (int badSide : {0, -12}) {
        const QPixmap pm = BrandBadge::composeBadge(badSide, 1.0, disc, ring);
        QVERIFY(!pm.isNull());
        QVERIFY(pm.width() >= 1 && pm.height() >= 1);
    }
    for (qreal badDpr : {0.0, -2.0,
                         std::numeric_limits<qreal>::quiet_NaN(),
                         std::numeric_limits<qreal>::infinity()}) {
        const QPixmap pm = BrandBadge::composeBadge(24, badDpr, disc, ring);
        QVERIFY(!pm.isNull());
        QCOMPARE(pm.devicePixelRatio(), 1.0);
    }
}

void BrandBadgeTest::darkMedallionRendersChampagneGoldBezel() {
    const QPixmap pm = BrandBadge::composeBadge(
        28, 2.0, QColor(0x0a, 0x0a, 0x0b), QColor(0xce, 0x9f, 0x58, 240));
    const QImage img = pm.toImage().convertToFormat(QImage::Format_ARGB32);
    QCOMPARE(img.size(), QSize(56, 56));
    // 左上香槟鎏金高光圈位置(距外缘约 2px 的 45° 环点: cx=28, r≈25.4 -> x=10,y=10)
    const QRgb topGold = img.pixel(10, 10);
    QVERIFY2(qAlpha(topGold) > 200 && qRed(topGold) > qGreen(topGold)
                 && qGreen(topGold) > qBlue(topGold)
                 && (qRed(topGold) - qBlue(topGold)) >= 35,
             "红黑徽章外圈应呈香槟鎏金暖金属色而非灰白脏边");
    // 底缘外侧不应再拖出浓重黑煤灰偏移投影
    QVERIFY2(qAlpha(img.pixel(28, 55)) < 80,
             "红黑徽章底部不应向下溢出黑煤灰偏移阴影");
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(BrandBadge, BrandBadgeTest)
#include "BrandBadgeTest.moc"
