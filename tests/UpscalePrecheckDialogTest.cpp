// B7-T2 处理前检查:两条可行出路可选、整张图那一行列出原因但不能选。
#include "UpscalePrecheckDialog.h"

#include <QtTest>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>

class UpscalePrecheckDialogTest final : public QObject {
    Q_OBJECT
private slots:
    void offersRegionAndDownscaleButNotWhole() {
        QImage source(1600, 1600, QImage::Format_ARGB32);
        source.fill(Qt::gray);
        upscale::UpscalePrecheckDialog dlg(source, 4);
        auto* region = dlg.findChild<QRadioButton*>(QStringLiteral("upscalePrecheckRegion"));
        auto* down = dlg.findChild<QRadioButton*>(QStringLiteral("upscalePrecheckDownscale"));
        auto* whole = dlg.findChild<QRadioButton*>(QStringLiteral("upscalePrecheckWhole"));
        QVERIFY(region && down && whole);
        QVERIFY(region->isEnabled() && down->isEnabled());
        QVERIFY(!whole->isEnabled());
        QVERIFY(region->isChecked());   // 推荐项默认选中
        QCOMPARE(dlg.choice(), upscale::UpscalePrecheckDialog::Choice::Region);
        auto* reason = dlg.findChild<QLabel*>(QStringLiteral("upscalePrecheckReason"));
        QVERIFY(reason && reason->text().contains(QStringLiteral("6400 × 6400")));
        auto* downSub = dlg.findChild<QLabel*>(QStringLiteral("upscalePrecheckDownscaleSub"));
        QVERIFY(downSub && downSub->text().contains(QStringLiteral("1448 × 1448")));
        QCOMPARE(dlg.downscaledSize(), QSize(1448, 1448));
        down->setChecked(true);
        QCOMPARE(dlg.choice(), upscale::UpscalePrecheckDialog::Choice::Downscale);
        QVERIFY(dlg.findChild<QPushButton*>(QStringLiteral("upscalePrecheckStart"))->isEnabled());
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(UpscalePrecheckDialog, UpscalePrecheckDialogTest)
#include "UpscalePrecheckDialogTest.moc"
