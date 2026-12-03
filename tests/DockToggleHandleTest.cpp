// 缩略图坞折叠手柄(app.html .dock-toggle):点击发信号、收起态翻转箭头、
// 尺寸随字体自适应(1080p/4K 不写死像素)、随主题令牌换肤。

#include "DockToggleHandle.h"

#include <QSignalSpy>
#include <QtTest>

using janus::ui::DockToggleHandle;

class DockToggleHandleTest : public QObject {
    Q_OBJECT
private slots:
    void clickEmitsClicked();
    void collapsedStateFlipsChevron();
    void sizeScalesWithFont();
    void retintFillsSurface();
};

void DockToggleHandleTest::clickEmitsClicked() {
    DockToggleHandle h;
    h.resize(h.sizeHint());
    QCOMPARE(h.objectName(), QStringLiteral("dockToggle"));
    QSignalSpy spy(&h, &QAbstractButton::clicked);
    QTest::mouseClick(&h, Qt::LeftButton);
    QCOMPARE(spy.count(), 1);
}

void DockToggleHandleTest::collapsedStateFlipsChevron() {
    DockToggleHandle h;
    QVERIFY(!h.isCollapsed());                       // 默认展开:箭头朝下
    h.resize(h.sizeHint());
    const QImage down = h.grab().toImage();
    h.setCollapsed(true);                            // 收起:箭头旋转 180° 朝上
    QVERIFY(h.isCollapsed());
    QVERIFY(h.property("collapsed").toBool());       // 集成侧经 meta 属性读态
    const QImage up = h.grab().toImage();
    QVERIFY(!down.isNull() && !up.isNull());
    QVERIFY2(down != up, "收起/展开两态箭头方向应不同");
}

void DockToggleHandleTest::sizeScalesWithFont() {
    DockToggleHandle h;
    QFont small = h.font(); small.setPointSize(8);  h.setFont(small);
    const QSize s1 = h.sizeHint();
    QFont large = h.font(); large.setPointSize(22); h.setFont(large);
    const QSize s2 = h.sizeHint();
    QVERIFY2(s2.width() > s1.width() && s2.height() > s1.height(),
             "手柄尺寸应随字号增大(自适应,非写死)");
}

void DockToggleHandleTest::retintFillsSurface() {
    DockToggleHandle h;
    DockToggleHandle::Theme t;
    t.surface  = QColor(200, 30, 30);   // 用醒目红验证填充确随 retint 换色
    t.hover    = t.surface;
    t.hairline = QColor(0, 0, 0);
    t.icon     = QColor(255, 255, 255);
    h.retint(t);
    h.resize(h.sizeHint());
    const QImage img = h.grab().toImage();
    bool hasFill = false;
    for (int y = 0; y < img.height() && !hasFill; ++y)
        for (int x = 0; x < img.width() && !hasFill; ++x) {
            const QColor c = img.pixelColor(x, y);
            if (qAbs(c.red() - 200) <= 20 && c.green() <= 60 && c.blue() <= 60)
                hasFill = true;
        }
    QVERIFY2(hasFill, "retint 后面板应以主题 surface 色填充");
}

#include "SuiteRunner.h"
JANUS_TEST_MAIN(DockToggleHandle, DockToggleHandleTest)
#include "DockToggleHandleTest.moc"
