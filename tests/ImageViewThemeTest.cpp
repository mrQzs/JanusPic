#include "ImageView.h"

#include "janus/plugin/IThemeService.h"

#include <QImage>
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
// S-SETTINGS 片2:含 Alpha 图的图像矩形内垫棋盘格(可开关,默认开)。
class ImageViewThemeTest : public QObject {
    Q_OBJECT
private slots:
    void defaultBackgroundWithoutTheme();
    void backgroundFollowsStageToken();
    void clearingThemeFallsBack();
    void checkerboardPaintsUnderAlphaImage();
    void checkerboardSkipsOpaqueImage();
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

// 片2:全透明 50×50 图居中(默认策略小图 1:1)——图内区域应出现棋盘双灰
// (深舞台档 46,50,58 / 64,69,79),图外仍纯舞台色;关棋盘格后图内回舞台色。
void ImageViewThemeTest::checkerboardPaintsUnderAlphaImage() {
    ImageView view;
    view.resize(200, 200);
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QImage img(50, 50, QImage::Format_ARGB32);
    img.fill(Qt::transparent);
    view.setImage(img);
    QVERIFY(view.checkerboardEnabled());   // 默认开

    const auto sampleCenter = [&view]() {
        const QImage shot = view.viewport()->grab().toImage();
        QSet<QRgb> colors;
        const QPoint c(shot.width() / 2, shot.height() / 2);
        for (int dy = -12; dy <= 12; ++dy)
            for (int dx = -12; dx <= 12; ++dx)
                colors.insert(shot.pixel(c + QPoint(dx, dy)));
        return QPair<QImage, QSet<QRgb>>(shot, colors);
    };
    const auto [shot, colors] = sampleCenter();
    QVERIFY2(colors.contains(qRgb(46, 50, 58)), "深舞台棋盘暗格应在场");
    QVERIFY2(colors.contains(qRgb(64, 69, 79)), "深舞台棋盘亮格应在场");
    // 图外(视口角落)不垫格:仍是兜底舞台色。
    QCOMPARE(shot.pixel(3, 3), qRgb(32, 32, 32));

    view.setCheckerboardEnabled(false);
    const auto [shot2, colors2] = sampleCenter();
    QCOMPARE(int(colors2.size()), 1);
    QVERIFY(colors2.contains(qRgb(32, 32, 32)));   // 全透明图透出纯舞台色
}

void ImageViewThemeTest::checkerboardSkipsOpaqueImage() {
    ImageView view;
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

QTEST_MAIN(ImageViewThemeTest)
#include "ImageViewThemeTest.moc"
