// 批0 UI-Kit:JanusSlider 药丸滑块(设计 settings.css .sslider / edit.css
// .slider 双族)。契约:继承 QSlider(range/value/信号/键盘 API 不变,
// findChild<QSlider*> 兼容);点击即跳值+拖拽;双极中点填充;两族滑钮;
// 自绘随调色板(离屏渲染取样验证,勿目测)。
#include "janus/ui/JanusSlider.h"

#include <QImage>
#include <QPainter>
#include <QSignalSpy>
#include <QtTest/QtTest>

using janus::ui::JanusSlider;

namespace {
// 离屏渲染取样:控件画进 ARGB32 图,返回含强调色(调色板 Highlight)
// 像素的列集合(x 坐标去重),供填充方向断言。
QSet<int> accentColumns(JanusSlider& s) {
    QImage img(s.size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    s.render(&img);
    const QColor accent = s.palette().color(QPalette::Highlight);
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
        s.setRange(0, 100);
        s.resize(200, s.sizeHint().height());
        s.setValue(80);
        const QSet<int> hi = accentColumns(s);
        s.setValue(10);
        const QSet<int> lo = accentColumns(s);
        QVERIFY(!hi.isEmpty());
        QVERIFY(!lo.isEmpty());
        // 高值时强调色覆盖列数显著多于低值(填充自左生长)。
        QVERIFY2(hi.size() > lo.size() + 40,
                 qPrintable(QStringLiteral("hi=%1 lo=%2")
                                .arg(hi.size()).arg(lo.size())));
    }

    void bipolarFillGrowsFromCenter() {
        JanusSlider s;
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

QTEST_MAIN(JanusSliderTest)
#include "JanusSliderTest.moc"
