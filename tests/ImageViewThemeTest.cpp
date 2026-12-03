#include "ImageView.h"

#include "janus/uikit/ThemeStyleSheet.h"
#include "janus/plugin/IThemeService.h"

#include <QApplication>
#include <QEvent>
#include <QImage>
#include <QLabel>
#include <QScopeGuard>
#include <QtTest/QtTest>

using janus::ui::ImageView;
using janus::plugin::IThemeService;
using janus::plugin::ThemeAccent;
using janus::plugin::ThemeMode;
using janus::plugin::ThemeToken;

namespace {
// 极简假主题：仅对 Stage / TextFaint 返回可辨识色，其余给黑。
class FakeTheme final : public IThemeService {
public:
    ThemeMode   mode()   const override { return ThemeMode::Dark; }
    ThemeAccent accent() const override { return ThemeAccent::Viewer; }
    void setMode(ThemeMode) override {}
    void setAccent(ThemeAccent) override {}
    QColor color(ThemeToken t) const override {
        if (t == ThemeToken::Stage)     return QColor(10, 20, 30);
        if (t == ThemeToken::TextFaint) return QColor(120, 130, 140);
        return QColor(Qt::black);
    }
};
}  // namespace

// 画布舞台底色应随主题（Stage 令牌）；无主题时回退恒深兜底色。
// S-SETTINGS 片2:含 Alpha 图的图像矩形内垫棋盘格(可开关,默认关)。
class ImageViewThemeTest : public QObject {
    Q_OBJECT
private slots:
    void defaultBackgroundWithoutTheme();
    void backgroundFollowsStageToken();
    void clearingThemeFallsBack();
    void checkerboardPaintsUnderAlphaImage();
    void checkerboardSkipsOpaqueImage();
    void checkerboardUsesSourceAlphaSemantics();
    void checkerboardCoversLaterTransparentAnimFrames();
    void paletteAndAppPaletteChangeDoesNotRecurse();
};

void ImageViewThemeTest::defaultBackgroundWithoutTheme() {
    ImageView view;
    QCOMPARE(view.backgroundBrush().color(), QColor(32, 32, 32));   // 兜底恒深
}

void ImageViewThemeTest::backgroundFollowsStageToken() {
    FakeTheme theme;
    ImageView view;
    view.setThemeService(&theme);
    QCOMPARE(view.backgroundBrush().color(), QColor(10, 20, 30));   // = Stage
}

void ImageViewThemeTest::clearingThemeFallsBack() {
    FakeTheme theme;
    ImageView view;
    view.setThemeService(&theme);
    view.setThemeService(nullptr);                                  // 撤回主题
    QCOMPARE(view.backgroundBrush().color(), QColor(32, 32, 32));   // 回到兜底
}

// 片2:全透明 50×50 图居中(默认策略小图 1:1)——默认透出舞台色,开启后出现棋盘双灰
// (深舞台档 46,50,58 / 64,69,79),图外仍纯舞台色;关棋盘格后图内回舞台色。
void ImageViewThemeTest::checkerboardPaintsUnderAlphaImage() {
    ImageView view;
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QImage img(50, 50, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    view.setImage(img);
    QVERIFY(!view.checkerboardEnabled());   // 默认关

    const auto sampleCenter = [&view]() {
        const QImage shot = view.viewport()->grab().toImage();
        QSet<QRgb> colors;
        const QPoint c(shot.width() / 2, shot.height() / 2);
        for (int dy = -12; dy <= 12; ++dy)
            for (int dx = -12; dx <= 12; ++dx)
                colors.insert(shot.pixel(c + QPoint(dx, dy)));
        return QPair<QImage, QSet<QRgb>>(shot, colors);
    };
    const auto defaultColors = sampleCenter().second;
    QCOMPARE(int(defaultColors.size()), 1);
    QVERIFY(defaultColors.contains(qRgb(32, 32, 32)));

    view.setCheckerboardEnabled(true);
    const auto [shot, colors] = sampleCenter();
    // B3-13:深舞台棋盘格 #2A2A2E / #3A3A3E。
    QVERIFY2(colors.contains(qRgb(0x2A, 0x2A, 0x2E)), "深舞台棋盘暗格应在场");
    QVERIFY2(colors.contains(qRgb(0x3A, 0x3A, 0x3E)), "深舞台棋盘亮格应在场");
    // 图外(视口角落)不垫格:仍是兜底舞台色。
    QCOMPARE(shot.pixel(3, 3), qRgb(32, 32, 32));

    view.setCheckerboardEnabled(false);
    const auto [shot2, colors2] = sampleCenter();
    QCOMPARE(int(colors2.size()), 1);
    QVERIFY(colors2.contains(qRgb(32, 32, 32)));   // 全透明图透出纯舞台色
}

void ImageViewThemeTest::checkerboardSkipsOpaqueImage() {
    ImageView view;
    view.setCheckerboardEnabled(true);
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QImage img(50, 50, QImage::Format_RGB32);
    img.fill(QColor(180, 30, 30));
    view.setImage(img);
    const QImage shot = view.viewport()->grab().toImage();
    const QPoint c(shot.width() / 2, shot.height() / 2);
    QCOMPARE(shot.pixel(c), qRgb(180, 30, 30));   // 不含 Alpha:像素原样,无垫格
}

// 复核修正(中5):Alpha 语义按源帧实测,不从展示缓冲格式反推——WIC/TIFF
// 把不透明源正规化为 ARGB32,按格式判定会给每张不透明图垫被盖住的棋盘格
// (纯浪费,GPU 视口 FullViewportUpdate 放大成本)。
void ImageViewThemeTest::checkerboardUsesSourceAlphaSemantics() {
    ImageView view;
    view.setCheckerboardEnabled(true);
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    // 全不透明 ARGB32(WIC 正规化产物形态)→ 不垫格。
    QImage opaqueArgb(50, 50, QImage::Format_ARGB32);
    opaqueArgb.fill(QColor(10, 200, 60, 255));
    view.setImage(opaqueArgb);
    QVERIFY(!view.checkerboardActiveForTest());
    // 真含透明像素 → 垫格。
    QImage translucent(50, 50, QImage::Format_ARGB32);
    translucent.fill(QColor(10, 200, 60, 255));
    translucent.setPixelColor(25, 25, QColor(0, 0, 0, 0));
    view.setImage(translucent);
    QVERIFY(view.checkerboardActiveForTest());
    // 无 Alpha 通道格式恒不垫;清空后同样复位。
    QImage rgb(50, 50, QImage::Format_RGB32);
    rgb.fill(QColor(1, 2, 3));
    view.setImage(rgb);
    QVERIFY(!view.checkerboardActiveForTest());
    view.clearImage();
    QVERIFY(!view.checkerboardActiveForTest());
}

// 确认轮修正(动画 Alpha):合法 APNG 可首帧不透明、后帧才透明(ApngDecoder
// 测试已证)——判定由解码侧随 ApngResult.anyFrameHasAlpha 携带,画布消费该
// 结论:置真自首帧起垫格(不等播到透明帧),置假恒不垫(ARGB32 存储格式
// 不反推);解码侧置位正确性由 ApngDecoderTest 覆盖。
void ImageViewThemeTest::checkerboardCoversLaterTransparentAnimFrames() {
    ImageView view;
    view.setCheckerboardEnabled(true);
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));

    QImage opaque(40, 40, QImage::Format_ARGB32);
    opaque.fill(QColor(20, 40, 60, 255));
    QImage holed(40, 40, QImage::Format_ARGB32);
    holed.fill(QColor(20, 40, 60, 255));
    holed.setPixelColor(10, 10, QColor(0, 0, 0, 0));

    janus::core::ApngResult seq;
    seq.frames.push_back({opaque, 40});
    seq.frames.push_back({holed, 40});
    seq.anyFrameHasAlpha = true;   // 解码侧口径:任一帧含透明
    view.setFrameSequence(seq);
    QVERIFY2(view.checkerboardActiveForTest(),
             "后帧含透明的序列应自首帧起垫格");

    janus::core::ApngResult allOpaque;
    allOpaque.frames.push_back({opaque, 40});
    allOpaque.frames.push_back({opaque, 40});
    view.setFrameSequence(allOpaque);   // anyFrameHasAlpha 缺省 false
    QVERIFY2(!view.checkerboardActiveForTest(),
             "全不透明序列不得垫格(展示缓冲为 ARGB32 也不例外)");
}

void ImageViewThemeTest::paletteAndAppPaletteChangeDoesNotRecurse() {
    const QPalette origPal = qApp->palette();
    const auto restorePal = qScopeGuard([&] { qApp->setPalette(origPal); });

    class MutableTheme final : public IThemeService {
    public:
        ThemeMode m = ThemeMode::Light;
        ThemeMode mode() const override { return m; }
        ThemeAccent accent() const override { return ThemeAccent::Viewer; }
        void setMode(ThemeMode mode) override { m = mode; }
        void setAccent(ThemeAccent) override {}
        QColor color(ThemeToken t) const override {
            if (t == ThemeToken::Stage)
                return m == ThemeMode::Dark ? QColor(22, 22, 22) : QColor(230, 230, 230);
            if (t == ThemeToken::TextFaint)
                return m == ThemeMode::Dark ? QColor(140, 140, 140) : QColor(110, 110, 110);
            return QColor(Qt::black);
        }
    } theme;

    ImageView view;
    view.setThemeService(&theme);
    view.resize(240, 240);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QCOMPARE(view.backgroundBrush().color(), QColor(230, 230, 230));

    theme.m = ThemeMode::Dark;
    qApp->setPalette(janus::uikit::buildPalette(ThemeMode::Dark, ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QCOMPARE(view.backgroundBrush().color(), QColor(22, 22, 22));

    theme.m = ThemeMode::Light;
    qApp->setPalette(janus::uikit::buildPalette(ThemeMode::Light, ThemeAccent::Viewer));
    QCoreApplication::processEvents();
    QCOMPARE(view.backgroundBrush().color(), QColor(230, 230, 230));

    QEvent palEv(QEvent::PaletteChange);
    QCoreApplication::sendEvent(&view, &palEv);
    QCOMPARE(view.backgroundBrush().color(), QColor(230, 230, 230));
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewTheme, ImageViewThemeTest)
#include "ImageViewThemeTest.moc"
