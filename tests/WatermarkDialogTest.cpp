// 片6 水印画布拖拽微调:预览上拖动累计 Placement::offset(源图像素,
// 预览缩放比换算),换九宫格锚点复位归零。

#include "WatermarkDialog.h"

#include <QtTest>
#include <QComboBox>
#include <QLabel>
#include <QMouseEvent>

namespace {
QImage makeSource() {
    QImage img(720, 480, QImage::Format_ARGB32);   // previewBase 缩至 360×240,scale=0.5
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
        // 预览 delta(20,10) ÷ scale 0.5 → 源图偏移(40,20)。
        QCOMPARE(dlg.placement().offset, QPoint(40, 20));

        // 二次拖拽继续累计。
        sendMouse(preview, QEvent::MouseButtonPress, start,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseMove, start + QPoint(-10, 5),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseButtonRelease, start + QPoint(-10, 5),
                  Qt::LeftButton, Qt::NoButton);
        QCOMPARE(dlg.placement().offset, QPoint(20, 30));
    }

    void anchorChangeResetsOffset() {
        WatermarkDialog dlg(makeSource());
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        auto* preview = dlg.findChild<QLabel*>(QStringLiteral("wmPreview"));
        auto* anchor = dlg.findChild<QComboBox*>(QStringLiteral("wmAnchor"));
        QVERIFY(preview && anchor);

        const QPoint start = preview->rect().center();
        sendMouse(preview, QEvent::MouseButtonPress, start,
                  Qt::LeftButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseMove, start + QPoint(8, 8),
                  Qt::NoButton, Qt::LeftButton);
        sendMouse(preview, QEvent::MouseButtonRelease, start + QPoint(8, 8),
                  Qt::LeftButton, Qt::NoButton);
        QVERIFY(dlg.placement().offset != QPoint(0, 0));

        anchor->setCurrentIndex((anchor->currentIndex() + 1)
                                % anchor->count());   // 换锚点 → 复位
        QCOMPARE(dlg.placement().offset, QPoint(0, 0));
    }
};

QTEST_MAIN(WatermarkDialogTest)
#include "WatermarkDialogTest.moc"
