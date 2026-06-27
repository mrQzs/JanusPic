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
class ImageViewThemeTest : public QObject {
    Q_OBJECT
private slots:
    void defaultBackgroundWithoutTheme();
    void backgroundFollowsStageToken();
    void clearingThemeFallsBack();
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

QTEST_MAIN(ImageViewThemeTest)
#include "ImageViewThemeTest.moc"
