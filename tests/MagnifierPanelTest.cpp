// 片G1(F04/P22) 画中画放大面板:采样对齐(聚焦点落 loupe 视口中心)+ 倍数钳位 + 绘制不崩。
// F04 片1:玻璃外壳 + 头部栏(pin/dock/close)+ loupe 区鼠标转发回父件。
// MagnifierPanel 为 ui/src 私有控件,直接编译其源(依赖 janus-core 的 OklchColor 准星色)。

#include "MagnifierPanel.h"

#include <QAbstractButton>
#include <QImage>
#include <QMouseEvent>
#include <QPixmap>
#include <QSignalSpy>
#include <QtTest/QtTest>

using janus::ui::MagnifierPanel;

namespace {

// 左半红、右半蓝的大图:聚焦点落哪半,loupe 中心即那色。
QImage halves(int w, int h) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::blue);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w / 2; ++x)
            img.setPixelColor(x, y, Qt::red);
    return img;
}

bool nearColor(QColor a, QColor b, int tol = 24) {
    return qAbs(a.red() - b.red()) <= tol && qAbs(a.green() - b.green()) <= tol
        && qAbs(a.blue() - b.blue()) <= tol;
}

// F04 片1:采样对齐契约改「loupe 视口中心」口径(面板中心落在外壳 chrome 上)。
QColor loupeCenterPixel(MagnifierPanel& panel) {
    return panel.grab().toImage().pixelColor(panel.loupeRectForTest().center());
}

// 记录收到的鼠标移动事件的父件(loupe 区转发观察靶)。
// 须开 mouseTracking:QApplication::notify 会丢弃「无按键且目标未开
// tracking」的 MouseMove;真实宿主(viewport)在放大镜激活时恒开 tracking
// (ImageView::syncMouseTracking),此处如实复刻。
class RecordingParent : public QWidget {
public:
    RecordingParent() { setMouseTracking(true); }
    int moves = 0;
    QPoint lastPos;
protected:
    void mouseMoveEvent(QMouseEvent* e) override {
        ++moves;
        lastPos = e->position().toPoint();
        QWidget::mouseMoveEvent(e);
    }
};

}  // namespace

class MagnifierPanelTest : public QObject {
    Q_OBJECT
private slots:
    void defaults() {
        MagnifierPanel panel;
        QVERIFY(!panel.hasSource());
        QCOMPARE(panel.zoom(), 3);
        // F04 片1:撤销整幅穿透(header 可点);默认未固定。
        QVERIFY(!panel.testAttribute(Qt::WA_TransparentForMouseEvents));
        QVERIFY(!panel.isPinned());
        // 头部三钮在位(objectName 是对外契约)。
        QVERIFY(panel.findChild<QAbstractButton*>(QStringLiteral("magPin")));
        QVERIFY(panel.findChild<QAbstractButton*>(QStringLiteral("magDock")));
        QVERIFY(panel.findChild<QAbstractButton*>(QStringLiteral("magClose")));
        // loupe 视口:正方形,在头部栏之下、面板界内。
        const QRect lr = panel.loupeRectForTest();
        QCOMPARE(lr.width(), lr.height());
        QVERIFY(lr.top() > 0);
        QVERIFY(panel.rect().contains(lr));
    }

    void zoomClamps() {
        MagnifierPanel panel;
        panel.setZoom(1);   QCOMPARE(panel.zoom(), 2);    // 下限
        panel.setZoom(100); QCOMPARE(panel.zoom(), 16);   // 上限
        panel.setZoom(5);   QCOMPARE(panel.zoom(), 5);
    }

    void focusMapsToLoupeCenter() {
        // 聚焦红区 → loupe 中心为红;聚焦蓝区 → 中心为蓝。验证「聚焦点对准
        // loupe 视口中心」(F04 片1:外壳加入后契约锚点从面板中心改为 loupe 中心)。
        MagnifierPanel panel;
        panel.setSource(halves(400, 400));
        QVERIFY(panel.hasSource());

        panel.setFocusPoint(QPoint(100, 200));   // 红区深处(x<200)
        QVERIFY2(nearColor(loupeCenterPixel(panel), Qt::red),
                 qPrintable(loupeCenterPixel(panel).name()));

        panel.setFocusPoint(QPoint(300, 200));   // 蓝区深处
        QVERIFY2(nearColor(loupeCenterPixel(panel), Qt::blue),
                 qPrintable(loupeCenterPixel(panel).name()));
    }

    void edgeFocusDoesNotCrash() {
        // 聚焦角点:源区被裁,聚焦点仍对准中心,绘制不崩。
        MagnifierPanel panel;
        panel.setSource(halves(200, 200));
        panel.setFocusPoint(QPoint(0, 0));
        QVERIFY(!panel.grab().isNull());
        panel.setFocusPoint(QPoint(199, 199));
        QVERIFY(!panel.grab().isNull());
    }

    void emptySourcePaintsBareCrosshair() {
        // 无源图:只画外壳 + 深底 + 准星,不崩。
        MagnifierPanel panel;
        QVERIFY(!panel.hasSource());
        QVERIFY(!panel.grab().isNull());
    }

    void closeButtonEmitsCloseRequested() {
        MagnifierPanel panel;
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QSignalSpy spy(&panel, &MagnifierPanel::closeRequested);
        QVERIFY(spy.isValid());
        auto* btn = panel.findChild<QAbstractButton*>(QStringLiteral("magClose"));
        QVERIFY(btn);
        QTest::mouseClick(btn, Qt::LeftButton);
        QCOMPARE(spy.count(), 1);
    }

    void pinButtonTogglesPinned() {
        MagnifierPanel panel;
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QSignalSpy spy(&panel, &MagnifierPanel::pinnedChanged);
        QVERIFY(spy.isValid());
        auto* btn = panel.findChild<QAbstractButton*>(QStringLiteral("magPin"));
        QVERIFY(btn);
        QTest::mouseClick(btn, Qt::LeftButton);
        QVERIFY(panel.isPinned());
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.takeFirst().at(0).toBool(), true);
        QTest::mouseClick(btn, Qt::LeftButton);
        QVERIFY(!panel.isPinned());
        // setPinned 幂等:重复设同值不再发信号。
        panel.setPinned(false);
        QCOMPARE(spy.count(), 1);
    }

    void sourceSizeChangeClearsPin() {
        // 换不同尺寸源(换图/旋转)→ 固定点坐标失义,自动解除;同尺寸(动画
        // 换帧)→ 固定保持。
        MagnifierPanel panel;
        panel.setSource(halves(200, 200));
        panel.setPinned(true);
        panel.setSource(halves(200, 200));   // 同尺寸:动画帧
        QVERIFY(panel.isPinned());
        panel.setSource(halves(300, 200));   // 变尺寸:换图
        QVERIFY(!panel.isPinned());
        panel.setPinned(true);
        panel.setSource(QImage());           // 清源(关文档)
        QVERIFY(!panel.isPinned());
    }

    void readoutStoresSourceTruth() {
        // F04 片2:读数行存源真值坐标+色;HEX 口径=大写零填充(同状态栏)。
        MagnifierPanel panel;
        QVERIFY(!panel.hasReadoutForTest());
        panel.setReadout(QPoint(2184, 1130), QColor(74, 138, 162));
        QVERIFY(panel.hasReadoutForTest());
        QCOMPARE(panel.readoutPointForTest(), QPoint(2184, 1130));
        QCOMPARE(panel.readoutHexForTest(), QStringLiteral("#4A8AA2"));
        panel.setReadout(QPoint(0, 0), QColor(4, 8, 12));
        QCOMPARE(panel.readoutHexForTest(), QStringLiteral("#04080C"));
        panel.clearReadout();
        QVERIFY(!panel.hasReadoutForTest());
    }

    void gridDefaultsOnButtonToggles() {
        // 像素网格默认开(设计 props pixelGrid=true),按钮青色激活态双向同步。
        MagnifierPanel panel;
        QVERIFY(panel.pixelGridEnabled());
        auto* btn = panel.findChild<QAbstractButton*>(QStringLiteral("magGrid"));
        QVERIFY(btn);
        QVERIFY(btn->isCheckable());
        QVERIFY(btn->isChecked());
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        QTest::mouseClick(btn, Qt::LeftButton);
        QVERIFY(!panel.pixelGridEnabled());
        panel.setPixelGridEnabled(true);
        QVERIFY(btn->isChecked());
    }

    void gridPaintsOnlyAtZoom4Plus() {
        // 网格线:1px 白 16%,间距=倍率(1 格=1 源像素);仅 zoom>=4 显示。
        // 黑图上网格线亮度≈41,取「线上/线间」两点对比。
        MagnifierPanel panel;
        QImage black(400, 400, QImage::Format_RGB32);
        black.fill(Qt::black);
        panel.setSource(black);
        panel.setFocusPoint(QPoint(200, 200));
        panel.setZoom(8);
        const QPoint c = panel.loupeRectForTest().center();
        auto sample = [&](int dx, int dy) {
            return panel.grab().toImage().pixelColor(c.x() + dx, c.y() + dy);
        };
        // 垂直线落在 x≡loupe中心 (mod 8):+16 在线上,+20 在线间。
        QVERIFY2(sample(16, 4).red() >= 20,
                 qPrintable(sample(16, 4).name()));
        QVERIFY2(sample(20, 4).red() <= 8, qPrintable(sample(20, 4).name()));
        panel.setZoom(2);                       // zoom<4:即使开着也不画
        QVERIFY(sample(16, 4).red() <= 8);
        panel.setZoom(8);
        panel.setPixelGridEnabled(false);       // 关网格
        QVERIFY(sample(16, 4).red() <= 8);
    }

    void loupeAreaForwardsMouseToParent() {
        // loupe 区不拦鼠标:移动事件转发回父件(悬停追踪不断);头部栏自留。
        RecordingParent parent;
        parent.resize(600, 500);
        auto* panel = new MagnifierPanel(&parent);
        panel->move(50, 40);
        parent.show();
        QVERIFY(QTest::qWaitForWindowExposed(&parent));

        const QPoint inLoupe = panel->loupeRectForTest().center();
        QMouseEvent mv(QEvent::MouseMove, QPointF(inLoupe), QPointF(inLoupe),
                       panel->mapToGlobal(inLoupe), Qt::NoButton, Qt::NoButton,
                       Qt::NoModifier);
        QCoreApplication::sendEvent(panel, &mv);
        QCOMPARE(parent.moves, 1);
        // 转发坐标已换算到父件坐标系。
        QCOMPARE(parent.lastPos, panel->mapToParent(inLoupe));

        // 头部栏(loupe 之上)的移动不转发。
        const QPoint inHeader(panel->width() / 2,
                              panel->loupeRectForTest().top() / 4);
        QMouseEvent mv2(QEvent::MouseMove, QPointF(inHeader), QPointF(inHeader),
                        panel->mapToGlobal(inHeader), Qt::NoButton,
                        Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(panel, &mv2);
        QCOMPARE(parent.moves, 1);
    }
};

QTEST_MAIN(MagnifierPanelTest)
#include "MagnifierPanelTest.moc"
