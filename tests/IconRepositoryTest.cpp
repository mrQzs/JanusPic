// 矢量图标库:已知 id 渲出非空像素、未知 id 空、颜色影响渲染结果、qbar 全套图标在册。

#include "janus/uikit/IconRepository.h"

#include <QColor>
#include <QImage>
#include <QtTest>

using namespace janus::uikit;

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
    void allDesignIconsPresentAndRender();   // C4:82 枚设计名全量
    void dprAwareSuperSampling();            // F16/P58:超采样随目标 DPR 自适应
    void alphaTintPreserved();               // 金属渐变片复核:rgba 传色 alpha 不得丢
};

// 半透明传色(如窗控 rgba(0,0,0,.60))必须以对应不透明度渲出:SVG 注色曾走
// name(HexRgb) 丢 alpha,60% 黑被画成实心纯黑(Codex 复核中级项)。
void IconRepositoryTest::alphaTintPreserved() {
    const auto maxAlpha = [](const QImage& img) {
        int m = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                m = qMax(m, int(qAlpha(img.pixel(x, y))));
        return m;
    };
    const QImage translucent = IconRepository::pixmap(
        QStringLiteral("win-min"), QColor(0, 0, 0, 153), 18).toImage()
        .convertToFormat(QImage::Format_ARGB32);   // 非预乘,alpha 判读直接
    const int mT = maxAlpha(translucent);
    QVERIFY2(mT >= 140 && mT <= 166,
             qPrintable(QStringLiteral("60%% 黑描边峰值 alpha 应≈153,实测 %1").arg(mT)));
    const QImage opaque = IconRepository::pixmap(
        QStringLiteral("win-min"), QColor(0, 0, 0), 18).toImage()
        .convertToFormat(QImage::Format_ARGB32);
    QVERIFY2(maxAlpha(opaque) >= 250, "不透明传色仍应满 alpha");
}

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

    // 实心图标(favorite-on 用 fill="currentColor")同样必须随传色变化:
    // 外层 color 属性是 currentColor 的取值来源(Codex 审核中级项回归)。
    const QImage redF  = IconRepository::pixmap(QStringLiteral("favorite-on"),
                                                QColor(220, 30, 30), 24).toImage();
    const QImage blueF = IconRepository::pixmap(QStringLiteral("favorite-on"),
                                                QColor(30, 30, 220), 24).toImage();
    QVERIFY(!redF.isNull() && !blueF.isNull());
    QVERIFY(redF != blueF);
    bool sawRed = false;   // 且确实以传入红色着了色(非黑/透明兜底)
    for (int y = 0; y < redF.height() && !sawRed; ++y)
        for (int x = 0; x < redF.width(); ++x) {
            const QRgb px = redF.pixel(x, y);
            if (qAlpha(px) > 200 && qRed(px) > 180 && qBlue(px) < 80) {
                sawRed = true;
                break;
            }
        }
    QVERIFY(sawRed);
}

void IconRepositoryTest::allQuickBarIconsPresent() {
    for (const QString& id : {QStringLiteral("open"), QStringLiteral("prev"), QStringLiteral("next"),
                              QStringLiteral("fit"), QStringLiteral("actual"),
                              QStringLiteral("zoom-in"), QStringLiteral("zoom-out"),
                              QStringLiteral("rotate-cw"), QStringLiteral("rotate-ccw"),
                              QStringLiteral("search"), QStringLiteral("fullscreen"),
                              QStringLiteral("moon")}) {
        QVERIFY2(IconRepository::has(id), qPrintable(id));
    }
}

void IconRepositoryTest::windowControlIconsPresent() {
    for (const QString& id : {QStringLiteral("win-min"), QStringLiteral("win-max"),
                              QStringLiteral("win-restore"), QStringLiteral("win-close")})
        QVERIFY2(IconRepository::has(id), qPrintable(id));
}

void IconRepositoryTest::fullScreenBarIconsPresent() {
    // 全屏悬浮控制条:图像信息与退出全屏图标在册(其余复用 qbar 套)。
    for (const QString& id : {QStringLiteral("info"), QStringLiteral("fullscreen-exit")})
        QVERIFY2(IconRepository::has(id), qPrintable(id));
}

void IconRepositoryTest::zeroSizeIsEmpty() {
    QVERIFY(IconRepository::pixmap(QStringLiteral("open"), QColor(Qt::black), 0).isNull());
}

void IconRepositoryTest::allDesignIconsPresentAndRender() {
    // C4:设计稿 icons.js 82 枚全量在册(kebab 设计名),逐枚渲出非空像素。
    static const char* kDesignIcons[] = {
        "open", "folder", "fit", "actual", "zoom-in", "zoom-out",
        "rotate-cw", "rotate-ccw", "flip-h", "flip-v", "prev", "next",
        "first", "last", "fullscreen", "fullscreen-exit", "info", "pick",
        "aerial", "magnifier", "search", "thumbnails", "settings", "plugins",
        "favorite", "favorite-on", "sort", "crop", "adjust", "filter",
        "watermark", "border", "mosaic", "annotate", "enhance", "redeye",
        "histogram", "sun", "moon", "menu", "chevron-down", "close",
        "win-min", "win-max", "win-close", "check", "grid", "resize",
        "image", "image-off", "alert", "inbox", "clock", "download",
        "upload", "lock", "unlock", "link", "tile", "type", "play",
        "pause", "shuffle", "plus", "trash", "grip", "folder-out",
        "cursor", "arrow-ur", "line", "square", "circle", "callout",
        "highlight", "number", "eye-off", "print", "page", "layout-grid",
        "droplet", "margins", "stack",
    };
    QCOMPARE(int(std::size(kDesignIcons)), 82);   // 与 icons.js symbol 总数一致
    int checked = 0;
    for (const char* raw : kDesignIcons) {
        const QString id = QString::fromLatin1(raw);
        QVERIFY2(IconRepository::has(id), qPrintable(id));
        const QImage img =
            IconRepository::pixmap(id, QColor(20, 20, 20), 16).toImage();
        QVERIFY2(!img.isNull(), qPrintable(id));
        bool anyOpaque = false;
        for (int y = 0; y < img.height() && !anyOpaque; ++y)
            for (int x = 0; x < img.width(); ++x)
                if (qAlpha(img.pixel(x, y)) > 0) { anyOpaque = true; break; }
        QVERIFY2(anyOpaque, qPrintable(id));
        ++checked;
    }
    QCOMPARE(checked, 82);
    // 自造补充(设计无「还原」态)仍在册。
    QVERIFY(IconRepository::has(QStringLiteral("win-restore")));
}

void IconRepositoryTest::dprAwareSuperSampling() {
    // F16/P58:固定 2× 超采样在 >200% 屏发虚。新 4 参重载按目标 DPR 供给,
    // 超采样/烙入 DPR 因子 ss = clamp(ceil(targetDpr), 2, 4)。
    // 物理尺寸 = L*ss、devicePixelRatio()==ss、逻辑尺寸恒 L(跨 DPR 稳定)。
    const int L = 18;
    struct Case { qreal dpr; int ss; };
    const Case cases[] = {
        {1.0, 2}, {1.5, 2}, {2.0, 2},   // 下限 2:低 DPI 仍平滑下采样(= 旧行为)
        {2.5, 3}, {3.0, 3},             // 锐度供给:250%/300% 精确覆盖
        {3.5, 4}, {4.0, 4}, {8.0, 4},   // 上限钳 4:约束内存,越界不发散
    };
    for (const Case& c : cases) {
        const QString tag = QStringLiteral("dpr=%1").arg(c.dpr);
        const QPixmap pm =
            IconRepository::pixmap(QStringLiteral("open"), QColor(20, 20, 20), L, c.dpr);
        QVERIFY2(!pm.isNull(), qPrintable(tag));
        QCOMPARE(pm.size(), QSize(L * c.ss, L * c.ss));                    // 物理 = L*ss
        QCOMPARE(qRound(pm.devicePixelRatio()), c.ss);                     // 烙入 DPR = ss
        QCOMPARE(pm.deviceIndependentSize().toSize(), QSize(L, L));        // 逻辑恒 L
    }

    // 显式非法 DPR(≤0)走自动路径:不硬断物理值(offscreen DPR 可受
    // QT_SCALE_FACTOR 影响),只断非空 + 逻辑尺寸恒定 + 供给因子 ≥ 下限 2。
    const QPixmap autoPm =
        IconRepository::pixmap(QStringLiteral("open"), QColor(20, 20, 20), L, 0.0);
    QVERIFY(!autoPm.isNull());
    QCOMPARE(autoPm.deviceIndependentSize().toSize(), QSize(L, L));
    QVERIFY(qRound(autoPm.devicePixelRatio()) >= 2);

    // 3 参版 == 4 参版 targetDpr=0(自动):行为一致,旧调用点透明享受供给。
    const QPixmap threeArg =
        IconRepository::pixmap(QStringLiteral("open"), QColor(20, 20, 20), L);
    QVERIFY(!threeArg.isNull());
    QCOMPARE(threeArg.deviceIndependentSize().toSize(), QSize(L, L));
    QVERIFY(qRound(threeArg.devicePixelRatio()) >= 2);
    QCOMPARE(threeArg.size(), autoPm.size());   // 3 参 与 4 参(0) 同一路径

    // icon 4 参重载可用且非空。
    QVERIFY(!IconRepository::icon(QStringLiteral("open"), QColor(20, 20, 20), L, 3.0).isNull());
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(IconRepository, IconRepositoryTest)
#include "IconRepositoryTest.moc"
