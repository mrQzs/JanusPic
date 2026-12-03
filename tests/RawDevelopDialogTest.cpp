// B7-T5 RAW 显影对话框:先显示内嵌预览,后台解完半尺寸后切到「全尺寸」层级;
// 自定义白平衡才露出色温 / 色调;参数读写一致。
#include "RawDevelopDialog.h"
#include "TestDng.h"

#include "janus/uikit/EditToolKit.h"

#include <QtTest>
#include <QLabel>
#include <QSlider>
#include <QTemporaryDir>

class RawDevelopDialogTest final : public QObject {
    Q_OBJECT
private slots:
    void decodesInBackgroundAndMapsParams() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QImage src(96, 64, QImage::Format_RGBA64);
        src.fill(QColor::fromRgba64(0x3000, 0x3000, 0x3000));
        const QString path = tmp.filePath(QStringLiteral("shot.dng"));
        QVERIFY(janus::test::writeLinearDng(path, src));
        QImage embedded(48, 32, QImage::Format_ARGB32);
        embedded.fill(Qt::darkGray);

        janus::core::RawDevelopParams start;
        start.exposure = 0.3;
        janus::ui::RawDevelopDialog dlg(path, embedded, QSize(96, 64), start);
        auto* exposure = dlg.findChild<QSlider*>(QStringLiteral("rawExposure"));
        QVERIFY(exposure);
        QCOMPARE(exposure->value(), 30);
        auto* fullState = dlg.findChild<QLabel*>(QStringLiteral("rawTierState1"));
        QVERIFY(fullState);
#ifdef JANUS_TEST_HAS_LIBRAW
        QTRY_VERIFY_WITH_TIMEOUT(dlg.property("decodedPreview").toBool(), 5000);
        QCOMPARE(fullState->text(), QStringLiteral("使用中"));
        QVERIFY(dlg.findChild<janus::uikit::EditNote*>(QStringLiteral("rawFallbackNote"))->isHidden());
#endif
        auto* temperature = dlg.findChild<QSlider*>(QStringLiteral("rawTemperature"));
        QVERIFY(temperature && !temperature->isVisibleTo(&dlg));
        dlg.findChild<janus::uikit::EditSegment*>(QStringLiteral("rawWhiteBalance"))->button(2)->click();   // 自定义
        QVERIFY(temperature->isVisibleTo(&dlg));
        temperature->setValue(4200);
        dlg.findChild<QSlider*>(QStringLiteral("rawSharpen"))->setValue(30);
        const auto p = dlg.params();
        QCOMPARE(p.whiteBalance, janus::core::RawDevelopParams::WhiteBalance::Custom);
        QCOMPARE(p.temperature, 4200.0);
        QCOMPARE(p.exposure, 0.3);
        QCOMPARE(p.sharpen, 30);
        QTRY_VERIFY_WITH_TIMEOUT(!dlg.findChild<QLabel*>(QStringLiteral("rawPreview"))->pixmap().isNull(), 2000);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(RawDevelopDialog, RawDevelopDialogTest)
#include "RawDevelopDialogTest.moc"
