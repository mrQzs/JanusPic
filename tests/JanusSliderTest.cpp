// 批0 UI-Kit:JanusSlider 药丸滑块(设计 settings.css .sslider / edit.css
// .slider 双族)。契约:继承 QSlider(range/value/信号/键盘 API 不变,
// findChild<QSlider*> 兼容);点击即跳值+拖拽;双极中点填充;两族滑钮;
// 自绘随调色板(离屏渲染取样验证,勿目测)。
#include "janus/uikit/JanusSlider.h"

#include <QImage>
#include <QPainter>
#include <QSignalSpy>
#include <QVBoxLayout>
#include <QtTest/QtTest>

#include <algorithm>
#include <climits>

using janus::uikit::JanusSlider;

namespace {
// 复核修正 M3:确定性调色板——环境调色板下 Highlight 可能贴近轨道混色
// 而假红/假绿;取样只认与其余角色都远离的高饱和品红。
void applyTestPalette(QWidget& w) {
    QPalette pal = w.palette();
    pal.setColor(QPalette::Window, QColor(0x20, 0x20, 0x20));
    pal.setColor(QPalette::WindowText, QColor(0xe0, 0xe0, 0xe0));
    pal.setColor(QPalette::Base, QColor(0xff, 0xff, 0xff));
    pal.setColor(QPalette::Accent, QColor(0xff, 0x00, 0x80));   // 填充 = accent.ring
    w.setPalette(pal);
}

// 离屏渲染取样:控件画进 ARGB32 图,返回含强调色(调色板 Highlight)
// 像素的列集合(x 坐标去重),供填充方向/锚定断言。
QSet<int> accentColumns(JanusSlider& s) {
    QImage img(s.size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    s.render(&img);
    const QColor accent = s.palette().color(QPalette::Accent);
    QSet<int> cols;
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.alpha() > 200 && qAbs(c.red() - accent.red()) < 24
                && qAbs(c.green() - accent.green()) < 24
                && qAbs(c.blue() - accent.blue()) < 24)
                cols.insert(x);
        }
    return cols;
}

int minOf(const QSet<int>& s) { return *std::min_element(s.begin(), s.end()); }
int maxOf(const QSet<int>& s) { return *std::max_element(s.begin(), s.end()); }
}  // namespace

class JanusSliderTest : public QObject {
    Q_OBJECT
private slots:
    void inheritsQSliderContract() {
        JanusSlider s;
        // findChild<QSlider*> 兼容(六屏返工不改既有测试定位方式)。
        QVERIFY(qobject_cast<QSlider*>(&s));
        s.setRange(0, 100);
        s.setValue(37);
        QCOMPARE(s.value(), 37);
        QCOMPARE(s.orientation(), Qt::Horizontal);
        // 设计无垂直变体:构造入参 Vertical 降级为 Horizontal。
        JanusSlider v(Qt::Vertical);
        QCOMPARE(v.orientation(), Qt::Horizontal);
        QVERIFY(s.sizeHint().width() > 0);
        QVERIFY(s.sizeHint().height() > 0);
        QVERIFY(s.minimumSizeHint().height() > 0);
    }

    void clickJumpsToPosition() {
        JanusSlider s;
        s.setRange(0, 100);
        s.setValue(0);
        s.resize(220, s.sizeHint().height());
        QSignalSpy moved(&s, &QSlider::valueChanged);
        // 点近右端 → 值跳到高段(设计 .slider 透明 input 语义:点击即取值)。
        QTest::mouseClick(&s, Qt::LeftButton, {},
                          QPoint(s.width() - 3, s.height() / 2));
        QVERIFY2(s.value() > 90, qPrintable(QString::number(s.value())));
        QVERIFY(moved.count() >= 1);
        // 点近左端 → 回低段。
        QTest::mouseClick(&s, Qt::LeftButton, {}, QPoint(3, s.height() / 2));
        QVERIFY2(s.value() < 10, qPrintable(QString::number(s.value())));
        // 中点 → 半程附近。
        QTest::mouseClick(&s, Qt::LeftButton, {},
                          QPoint(s.width() / 2, s.height() / 2));
        QVERIFY2(qAbs(s.value() - 50) <= 4,
                 qPrintable(QString::number(s.value())));
    }

    void dragTracksPointer() {
        JanusSlider s;
        s.setRange(0, 100);
        s.setValue(0);
        s.resize(220, s.sizeHint().height());
        QTest::mousePress(&s, Qt::LeftButton, {}, QPoint(20, s.height() / 2));
        QVERIFY(s.isSliderDown());
        const int atPress = s.value();
        QTest::mouseMove(&s, QPoint(s.width() - 20, s.height() / 2));
        // move 事件在按下态由控件自跟踪(不依赖全局鼠标)。
        QMouseEvent mv(QEvent::MouseMove,
                       QPointF(s.width() - 20, s.height() / 2.0),
                       QPointF(), Qt::NoButton, Qt::LeftButton, {});
        QApplication::sendEvent(&s, &mv);
        QVERIFY2(s.value() > atPress, qPrintable(QString::number(s.value())));
        QTest::mouseRelease(&s, Qt::LeftButton, {},
                            QPoint(s.width() - 20, s.height() / 2));
        QVERIFY(!s.isSliderDown());
    }

    void keyboardStillWorks() {
        JanusSlider s;
        s.setRange(0, 10);
        s.setValue(5);
        QTest::keyClick(&s, Qt::Key_Right);
        QCOMPARE(s.value(), 6);
        QTest::keyClick(&s, Qt::Key_Left);
        QCOMPARE(s.value(), 5);
    }

    void unipolarFillGrowsFromLeft() {
        JanusSlider s;
        applyTestPalette(s);
        s.setRange(0, 100);
        s.resize(200, s.sizeHint().height());
        s.setValue(80);
        const QSet<int> hi = accentColumns(s);
        s.setValue(10);
        const QSet<int> lo = accentColumns(s);
        QVERIFY(!hi.isEmpty());
        QVERIFY(!lo.isEmpty());
        // 复核修正 M3:锚定断言(非仅列数)——高值时填充从左端一直铺到
        // 值点(左端有色、右段有色);低值时右侧 2/3 无色(等宽右生长的
        // 错误实现过不了)。
        QVERIFY2(minOf(hi) < qRound(s.width() * 0.12),
                 qPrintable(QString::number(minOf(hi))));
        QVERIFY2(maxOf(hi) > qRound(s.width() * 0.70),
                 qPrintable(QString::number(maxOf(hi))));
        QVERIFY2(maxOf(lo) < qRound(s.width() * 0.35),
                 qPrintable(QString::number(maxOf(lo))));
        QVERIFY(hi.size() > lo.size() + 40);
    }

    void invertedAppearanceAnchorsFillAtRight() {
        // 复核修正 H2:invertedAppearance=true(LTR)→ 最小值端在右,
        // 低值填充须靠右,高值铺满到左。
        JanusSlider s;
        applyTestPalette(s);
        s.setInvertedAppearance(true);
        s.setRange(0, 100);
        s.resize(200, s.sizeHint().height());
        s.setValue(10);
        const QSet<int> lo = accentColumns(s);
        QVERIFY(!lo.isEmpty());
        QVERIFY2(minOf(lo) > qRound(s.width() * 0.65),
                 qPrintable(QString::number(minOf(lo))));
        s.setValue(80);
        const QSet<int> hi = accentColumns(s);
        QVERIFY2(minOf(hi) < qRound(s.width() * 0.30),
                 qPrintable(QString::number(minOf(hi))));
        QVERIFY2(maxOf(hi) > qRound(s.width() * 0.85),
                 qPrintable(QString::number(maxOf(hi))));
        // 点击左端 → 反转语义下应取到高值(与方向键/基类一致)。
        QTest::mouseClick(&s, Qt::LeftButton, {}, QPoint(3, s.height() / 2));
        QVERIFY2(s.value() > 90, qPrintable(QString::number(s.value())));
    }

    void fullIntRangeIsSafe() {
        // 复核修正 H3:INT_MIN..INT_MAX 合法范围——span 64 位化前是
        // 有符号溢出 UB(绘制钉死起点/点击换算错值)。
        JanusSlider s;
        applyTestPalette(s);
        s.setRange(INT_MIN, INT_MAX);
        s.setValue(0);
        s.resize(200, s.sizeHint().height());
        QImage img(s.size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        s.render(&img);   // 渲染不崩,值点在中段
        QTest::mouseClick(&s, Qt::LeftButton, {},
                          QPoint(s.width() - 3, s.height() / 2));
        QVERIFY2(s.value() > INT_MAX / 2,
                 qPrintable(QString::number(s.value())));
        QTest::mouseClick(&s, Qt::LeftButton, {}, QPoint(3, s.height() / 2));
        QVERIFY2(s.value() < INT_MIN / 2,
                 qPrintable(QString::number(s.value())));
    }

    void verticalOrientationCoercedBack() {
        // 复核修正 M1:继承的 setOrientation 槽/属性写入也拉回横向。
        JanusSlider s;
        s.setOrientation(Qt::Vertical);
        QCOMPARE(s.orientation(), Qt::Horizontal);
        s.setProperty("orientation", Qt::Vertical);
        QCOMPARE(s.orientation(), Qt::Horizontal);
    }

    void narrowerThanKnobKeepsValue() {
        // 复核修正 M2:窄于滑钮零行程——点击保持现值,渲染不崩。
        JanusSlider s;
        applyTestPalette(s);
        s.setRange(0, 100);
        s.setValue(42);
        s.resize(qRound(s.sizeHint().height() * 0.6), s.sizeHint().height());
        QTest::mouseClick(&s, Qt::LeftButton, {},
                          QPoint(s.width() / 2, s.height() / 2));
        QCOMPARE(s.value(), 42);
        QImage img(s.size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        s.render(&img);
        QVERIFY(!img.isNull());
    }

    void clickTakesFocusAndArrowsFollow() {
        // 复核修正 H1:点击取焦,方向键随后作用于本件(真实父窗)。
        QWidget host;
        auto* other = new JanusSlider(&host);
        auto* s = new JanusSlider(&host);
        s->setRange(0, 100);
        auto* lay = new QVBoxLayout(&host);
        lay->addWidget(other);
        lay->addWidget(s);
        host.resize(300, 120);
        host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        host.activateWindow();
        other->setFocus();
        QTest::mouseClick(s, Qt::LeftButton, {},
                          QPoint(s->width() / 2, s->height() / 2));
        QVERIFY(s->hasFocus());
        const int atClick = s->value();
        QTest::keyClick(s, Qt::Key_Right);
        QCOMPARE(s->value(), atClick + 1);
    }

    void pressMoveReleaseSignalOrder() {
        // 信号契约:press→sliderPressed+valueChanged;move→sliderMoved;
        // release→sliderReleased(tracking 默认 true)。
        JanusSlider s;
        s.setRange(0, 100);
        s.setValue(0);
        s.resize(220, s.sizeHint().height());
        QSignalSpy pressed(&s, &QSlider::sliderPressed);
        QSignalSpy moved(&s, &QSlider::sliderMoved);
        QSignalSpy released(&s, &QSlider::sliderReleased);
        QSignalSpy changed(&s, &QSlider::valueChanged);
        QTest::mousePress(&s, Qt::LeftButton, {}, QPoint(60, s.height() / 2));
        QCOMPARE(pressed.count(), 1);
        QVERIFY(changed.count() >= 1);
        QMouseEvent mv(QEvent::MouseMove, QPointF(160, s.height() / 2.0),
                       QPointF(), Qt::NoButton, Qt::LeftButton, {});
        QApplication::sendEvent(&s, &mv);
        QVERIFY(moved.count() >= 1);
        QTest::mouseRelease(&s, Qt::LeftButton, {},
                            QPoint(160, s.height() / 2));
        QCOMPARE(released.count(), 1);
    }

    void bipolarFillGrowsFromCenter() {
        JanusSlider s;
        applyTestPalette(s);
        s.setBipolar(true);
        QVERIFY(s.isBipolar());
        s.setRange(-100, 100);
        s.resize(200, s.sizeHint().height());
        // 值 0:仅滑钮着色,无长填充段。
        s.setValue(0);
        const int zero = accentColumns(s).size();
        // 正值:填充自中点向右——右半强调列显著增多,左半不增。
        s.setValue(80);
        const QSet<int> pos = accentColumns(s);
        int leftCols = 0, rightCols = 0;
        for (int x : pos) (x < s.width() / 2 ? leftCols : rightCols)++;
        QVERIFY2(rightCols > leftCols + 20,
                 qPrintable(QStringLiteral("L=%1 R=%2")
                                .arg(leftCols).arg(rightCols)));
        QVERIFY(int(pos.size()) > zero + 30);
        // 负值:填充向左。
        s.setValue(-80);
        const QSet<int> neg = accentColumns(s);
        leftCols = rightCols = 0;
        for (int x : neg) (x < s.width() / 2 ? leftCols : rightCols)++;
        QVERIFY2(leftCols > rightCols + 20,
                 qPrintable(QStringLiteral("L=%1 R=%2")
                                .arg(leftCols).arg(rightCols)));
    }

    void knobStyleAndDisabledPaintSmoke() {
        JanusSlider s;
        s.setRange(0, 100);
        s.setValue(50);
        s.resize(200, s.sizeHint().height());
        s.setKnobStyle(JanusSlider::KnobStyle::Outline);
        QCOMPARE(s.knobStyle(), JanusSlider::KnobStyle::Outline);
        QImage img(s.size(), QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        s.render(&img);
        QVERIFY(!img.isNull());
        s.setEnabled(false);   // 禁用态渲染不崩(取 Disabled 色组)。
        img.fill(Qt::transparent);
        s.render(&img);
        s.setEnabled(true);
        // 禁用态不可交互:点击不改值。
        s.setValue(50);
        s.setEnabled(false);
        QTest::mouseClick(&s, Qt::LeftButton, {}, QPoint(3, s.height() / 2));
        QCOMPARE(s.value(), 50);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(JanusSlider, JanusSliderTest)
#include "JanusSliderTest.moc"
