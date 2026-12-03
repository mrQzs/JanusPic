// B7-T6 镜头校正对话框:EXIF 能匹配上时三个开关都可用,参数带着镜头键;「调整…」能回填。
#include "LensDialog.h"

#include "janus/uikit/EditToolKit.h"

#include <QtTest>
#include <QComboBox>
#include <QLabel>

class LensDialogTest final : public QObject {
    Q_OBJECT
private slots:
    void matchedLensEnablesAllCorrections() {
        QImage img(300, 200, QImage::Format_ARGB32);
        img.fill(QColor(90, 120, 150));
        lens::ShotInfo shot;
        shot.make = QStringLiteral("Canon");
        shot.model = QStringLiteral("Canon EOS R6m2");
        shot.lens = QStringLiteral("RF24-105mm F4 L IS USM");
        shot.focal = 70;
        shot.aperture = 4;
        lens::LensDialog dlg(img, shot);
        QVERIFY(dlg.property("lensMatched").toBool());
        for (const char* name : {"lensDistortion", "lensVignetting", "lensTca"})
            QVERIFY(dlg.findChild<janus::uikit::EditSegment*>(QString::fromLatin1(name))->isEnabled());
        const QVariantMap p = dlg.params();
        QCOMPARE(p.value(QStringLiteral("lensModel")).toString(), QStringLiteral("Canon RF 24-105mm F4L IS USM"));
        QCOMPARE(p.value(QStringLiteral("focal")).toDouble(), 70.0);
        QVERIFY(p.value(QStringLiteral("distortion")).toBool());

        QVariantMap off = p;
        off.insert(QStringLiteral("distortion"), false);
        dlg.setInitialState(off);
        QCOMPARE(dlg.params().value(QStringLiteral("distortion")).toBool(), false);
        QVERIFY(!dlg.findChild<QLabel*>(QStringLiteral("lensPreview"))->pixmap().isNull());
    }

    void unknownLensFallsBackToVignetting() {
        QImage img(120, 80, QImage::Format_ARGB32);
        img.fill(Qt::gray);
        lens::ShotInfo shot;
        shot.lens = QStringLiteral("Mystery 35mm f/1.4");
        lens::LensDialog dlg(img, shot);
        QVERIFY(!dlg.property("lensMatched").toBool());
        QVERIFY(!dlg.findChild<janus::uikit::EditSegment*>(QStringLiteral("lensDistortion"))->isEnabled());
        QVERIFY(dlg.params().value(QStringLiteral("manualVignette")).toDouble() > 0);
        QVERIFY(dlg.findChild<QComboBox*>(QStringLiteral("lensChoice"))->count() > 100);   // 能手动选
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(LensDialog, LensDialogTest)
#include "LensDialogTest.moc"
