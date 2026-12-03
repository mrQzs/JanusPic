// 片6 水印画布拖拽微调:预览上拖动累计 Placement::offset(源图像素,
// 预览缩放比换算),换九宫格锚点复位归零。

#include "WatermarkDialog.h"

#include <QtTest>
#include <QCheckBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>

#include <cmath>

namespace {
QImage makeSource() {
    QImage img(720, 480, QImage::Format_ARGB32);   // previewBase 缩进 640×480 预览框
    img.fill(QColor(40, 90, 160));
    return img;
}
void sendMouse(QWidget* w, QEvent::Type type, QPoint pos,
               Qt::MouseButton btn, Qt::MouseButtons btns) {
    QMouseEvent e(type, QPointF(pos), QPointF(pos), QPointF(w->mapToGlobal(pos)),
                  btn, btns, Qt::NoModifier);
    QCoreApplication::sendEvent(w, &e);
}
}  // namespace

class WatermarkDialogTest : public QObject {
    Q_OBJECT
private slots:
    // B7-T4「调整…」:setInitialState 进去什么,textStyle()/placement() 就读出什么(含拖拽偏移)。
    void initialStateRoundTrips() {
        WatermarkDialog dlg(makeSource());
        watermark::TextStyle s;
        s.text = QStringLiteral("© Janus");
        s.font = QApplication::font();
        s.font.setPointSize(37);
        s.color = QColor(250, 10, 10);
        s.strokeWidth = 4;
        watermark::Placement p;
        p.anchor = watermark::Anchor::TopCenter;
        p.offset = QPoint(7, -3);
        p.opacity = 0.55;
        p.rotationDeg = -20;
        p.margin = 12;
        dlg.setInitialState(s, p);
        const auto style = dlg.textStyle();
        const auto place = dlg.placement();
        QCOMPARE(style.text, s.text);
        QCOMPARE(style.font.pointSize(), 37);
        QCOMPARE(style.color, s.color);
        QCOMPARE(style.strokeWidth, 4);
        QVERIFY(!style.shadow && !style.backplate);
        QCOMPARE(place.anchor, p.anchor);
        QCOMPARE(place.offset, p.offset);
        QCOMPARE(place.opacity, 0.55);
        QCOMPARE(place.rotationDeg, -20);
        QCOMPARE(place.margin, 12);
        QVERIFY(!place.tile);
    }

    void dragOnPreviewAccumulatesOffset() {
        WatermarkDialog dlg(makeSource());
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* preview = dlg.findChild<QLabel*>(QStringLiteral("wmPreview"));
        QVERIFY(preview);
        QCOMPARE(dlg.placement().offset, QPoint(0, 0));

        const QPoint start = preview->rect().center();
        sendMouse(preview, QEvent::MouseButtonPress, start,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseMove, start + QPoint(20, 10),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseButtonRelease, start + QPoint(20, 10),
                  Qt::LeftButton, Qt::NoButton);
        // 预览 delta ÷ 预览缩放比 → 源图偏移(B6-07 预览框 640×480,720 宽源图 scale = 640/720)。
        const double s = double(preview->pixmap().deviceIndependentSize().width()) / 720.0;
        const auto src = [s](int d) { return int(std::lround(d / s)); };
        QCOMPARE(dlg.placement().offset, QPoint(src(20), src(10)));

        // 二次拖拽继续累计。
        sendMouse(preview, QEvent::MouseButtonPress, start,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseMove, start + QPoint(-10, 5),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseButtonRelease, start + QPoint(-10, 5),
                  Qt::LeftButton, Qt::NoButton);
        QCOMPARE(dlg.placement().offset, QPoint(src(20) + src(-10), src(10) + src(5)));
    }

    // Codex 片6中级项:QLabel 居中留白不算画布——留白处按下不进入拖拽。
    void pressOnBlankMarginDoesNotDrag() {
        QImage tall(200, 480, QImage::Format_ARGB32);   // 竖窄→预览左右留白
        tall.fill(QColor(90, 60, 40));
        WatermarkDialog dlg(tall);
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* preview = dlg.findChild<QLabel*>(QStringLiteral("wmPreview"));
        QVERIFY(preview);
        const QSize pm = preview->pixmap().deviceIndependentSize().toSize();
        QVERIFY(preview->width() > pm.width() + 8);     // 确有水平留白
        const QPoint blank(2, preview->height() / 2);   // 最左留白
        sendMouse(preview, QEvent::MouseButtonPress, blank,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseMove, blank + QPoint(15, 0),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseButtonRelease, blank + QPoint(15, 0),
                  Qt::LeftButton, Qt::NoButton);
        QCOMPARE(dlg.placement().offset, QPoint(0, 0));
    }

    // Codex 片6中级项:tile(相位)/非 tile(锚点)offset 语义不同,切换复位。
    void tileToggleResetsOffset() {
        WatermarkDialog dlg(makeSource());
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* preview = dlg.findChild<QLabel*>(QStringLiteral("wmPreview"));
        auto* tile = dlg.findChild<QCheckBox*>(QStringLiteral("wmTile"));
        QVERIFY(preview && tile);
        const QPoint start = preview->rect().center();
        sendMouse(preview, QEvent::MouseButtonPress, start,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseMove, start + QPoint(12, 0),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseButtonRelease, start + QPoint(12, 0),
                  Qt::LeftButton, Qt::NoButton);
        QVERIFY(dlg.placement().offset != QPoint(0, 0));
        tile->toggle();
        QCOMPARE(dlg.placement().offset, QPoint(0, 0));
    }

    void anchorChangeResetsOffset() {
        WatermarkDialog dlg(makeSource());
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* preview = dlg.findChild<QLabel*>(QStringLiteral("wmPreview"));
        auto* anchor = dlg.findChild<QPushButton*>(QStringLiteral("wmAnchor0"));   // 九宫格左上
        QVERIFY(preview && anchor);

        const QPoint start = preview->rect().center();
        sendMouse(preview, QEvent::MouseButtonPress, start,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseMove, start + QPoint(8, 8),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseButtonRelease, start + QPoint(8, 8),
                  Qt::LeftButton, Qt::NoButton);
        QVERIFY(dlg.placement().offset != QPoint(0, 0));

        anchor->click();   // 换锚点(默认右下 → 左上) → 复位
        QCOMPARE(dlg.placement().offset, QPoint(0, 0));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(WatermarkDialog, WatermarkDialogTest)
#include "WatermarkDialogTest.moc"
