// 片6 水印画布拖拽微调:预览上拖动累计 Placement::offset(源图像素,
// 预览缩放比换算),换九宫格锚点复位归零。

#include "WatermarkDialog.h"

#include <QtTest>
#include <QCheckBox>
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
