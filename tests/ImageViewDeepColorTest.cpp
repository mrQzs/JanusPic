#include "ImageView.h"

#include "janus/core/Precision.h"

#include <QImage>
#include <QtTest/QtTest>

using janus::core::isDeepColor;
using janus::ui::ImageView;

// 16d(设计 D5):高位深帧「源保留、显示降 8」。m_source 供编辑链取真值,
// 显示 pixmap 与鸟瞰缩略全在 8-bit 上跑,交互性能与现状一致。
class ImageViewDeepColorTest : public QObject {
    Q_OBJECT

    static QImage deepImage() {
        QImage img(64, 48, QImage::Format_RGBA64);
        img.fill(Qt::black);
        reinterpret_cast<QRgba64*>(img.scanLine(5))[7] = qRgba64(51400, 1000, 65534, 65535);
        return img;
    }

private slots:
    void deepSourceKeptDeepButDisplayedShallow() {
        ImageView view;
        view.setImage(deepImage());
        QCOMPARE(view.currentSourceImage().format(), QImage::Format_RGBA64);  // 源不动
        const QRgba64 px =
            reinterpret_cast<const QRgba64*>(view.currentSourceImage().constScanLine(5))[7];
        QCOMPARE(px.red(), quint16(51400));  // 非 257 倍数:编辑链取到真 16-bit
        const QImage shown = view.displayedImageForTest();
        QVERIFY(!shown.isNull());
        QVERIFY(!isDeepColor(shown));        // 显示帧已显式降 8
    }

    void orientationKeepsSourceDeep() {
        ImageView view;
        view.setImage(deepImage());
        view.rotateRight();
        QCOMPARE(view.currentSourceImage().format(), QImage::Format_RGBA64);
        QCOMPARE(view.orientedImage().format(), QImage::Format_RGBA64);  // 正交变换保位深
        QVERIFY(!isDeepColor(view.displayedImageForTest()));
    }

    void shallowSourceStaysOnExistingPath() {
        ImageView view;
        QImage src(64, 48, QImage::Format_ARGB32);
        src.fill(QColor(10, 20, 30));
        view.setImage(src);
        QCOMPARE(view.currentSourceImage().format(), QImage::Format_ARGB32);  // 8-bit 零改动
        QVERIFY(!isDeepColor(view.displayedImageForTest()));
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(ImageViewDeepColor, ImageViewDeepColorTest)
#include "ImageViewDeepColorTest.moc"
