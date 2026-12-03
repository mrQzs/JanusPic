// B7-T6 镜头校正引擎:lensfun 分词与匹配、插值、畸变 / 暗角的像素结果。用仓库里固定的真实镜头库。
#include "LensCorrection.h"
#include "LensDatabase.h"

#include <QtTest>
#include <QFile>

using namespace lens;

namespace {
Database canonDb() {
    Database db;
    QFile file(QStringLiteral(JANUS_LENSFUN_DIR "/mil-canon.xml"));
    if (file.open(QIODevice::ReadOnly)) db.load(file.readAll());
    return db;
}
QImage gray(QSize size, QImage::Format format = QImage::Format_ARGB32) {
    QImage img(size, format);
    img.fill(QColor(128, 128, 128));
    return img;
}
}  // namespace

class LensCorrectionTest final : public QObject {
    Q_OBJECT
private slots:
    void fuzzyMatchingFollowsLensfun() {
        // 「F」单字母和单个「-」不算词;数字 / 字母按字符类切开。
        QCOMPARE(fuzzyWords(QStringLiteral("RF24-105mm F4 L IS USM")),
                 QStringList({"105", "24", "4", "is", "l", "mm", "rf", "usm"}));
        QCOMPARE(fuzzyWords(QStringLiteral("50.0 mm")), QStringList({"50", "mm"}));
        const QStringList exif = fuzzyWords(QStringLiteral("RF24-105mm F4 L IS USM"));
        QCOMPARE(fuzzyScore(exif, fuzzyWords(QStringLiteral("Canon RF 24-105mm F4L IS USM"))), 94);
        QCOMPARE(fuzzyScore(exif, fuzzyWords(QStringLiteral("Canon RF 24-105mm F4-7.1 IS STM"))), 0);   // usm 不在
    }

    void findsCameraAndLens() {
        const Database db = canonDb();
        const Camera* camera = db.findCamera(QStringLiteral("Canon"), QStringLiteral("Canon EOS R6m2"));
        QVERIFY(camera);
        QCOMPARE(camera->mount, QStringLiteral("Canon RF"));
        QCOMPARE(camera->displayName, QStringLiteral("Canon EOS R6 Mark II"));
        QCOMPARE(db.findCamera(QStringLiteral("Canon"), QStringLiteral("EOS R6 Mark II")), camera);   // LibRaw 的写法
        const auto matches = db.findLenses(camera, QStringLiteral("RF24-105mm F4 L IS USM"), 70);
        QVERIFY(!matches.isEmpty());
        QCOMPARE(matches.front().lens->model, QStringLiteral("Canon RF 24-105mm F4L IS USM"));
        QVERIFY(db.findLenses(camera, QStringLiteral("RF24-105mm F4 L IS USM"), 200).isEmpty());   // 焦距对不上
        QVERIFY(db.lensesFor(camera).size() > 10);
    }

    void interpolatesLikeLensfun() {
        const Database db = canonDb();
        const Lens* rf = db.lens(QStringLiteral("Canon"), QStringLiteral("Canon RF 24-105mm F4L IS USM"));
        QVERIFY(rf);
        const Profile at70 = interpolate(*rf, 1.0, 70, 4, 1000);
        QCOMPARE(at70.distortionModel, DistortionModel::PTLens);
        QCOMPARE(at70.distortion[0], 0.00917);   // 正好有这个焦距:原样取
        const Profile at60 = interpolate(*rf, 1.0, 60, 4, 1000);
        QVERIFY(qAbs(at60.distortion[0] - (0.002353 + 0.00917) / 2) < 1e-9);   // 50 与 70 的中点
        const Profile wide = interpolate(*rf, 1.0, 24, 4, 1000);
        QVERIFY(wide.hasVignetting);
        QCOMPARE(wide.vignetting[0], -0.5432);   // 焦距 / 光圈 / 距离都对上:原样取
        QVERIFY(wide.hasTca());
        QVERIFY(!interpolate(*rf, 0.8, 70, 4, 1000).hasDistortion());   // 图比标定画幅还大:不能用
    }

    void distortionKeepsCenterAndFillsFrame() {
        Profile p;
        p.distortionModel = DistortionModel::Poly3;
        p.distortion[0] = 0.05;   // 枕形:校正后要放大才不露黑边
        Settings s;
        s.tca = s.vignetting = false;
        QVERIFY(autoScale(p, s, QSize(300, 200)) > 1.0);
        p.distortion[0] = -0.05;  // 桶形:可以缩小一点保住更多画面
        QVERIFY(autoScale(p, s, QSize(300, 200)) < 1.0);

        QImage img(301, 201, QImage::Format_ARGB32);
        img.fill(Qt::black);
        img.setPixelColor(150, 100, Qt::white);
        const QImage out = correct(img, p, s);
        QCOMPARE(out.size(), img.size());
        QCOMPARE(out.pixelColor(150, 100), QColor(Qt::white));   // 中心不动
        QCOMPARE(correct(img, p, s), out);   // 逐位可复现(编辑记录重算靠它)
    }

    void vignettingBrightensCornersInLinearLight() {
        Profile none;
        Settings s;
        s.distortion = s.tca = false;
        s.manualVignette = 0.5;
        for (const auto format : {QImage::Format_ARGB32, QImage::Format_RGBA64}) {
            const QImage out = correct(gray(QSize(301, 201), format), none, s);
            QCOMPARE(out.format(), format);
            QCOMPARE(out.pixelColor(150, 100).red(), 128);   // 中心增益为 1
            QVERIFY(out.pixelColor(0, 0).red() > 150);       // 角上补亮
            QVERIFY(out.pixelColor(0, 0).red() > out.pixelColor(150, 0).red());
        }
        s.vignetting = false;
        QCOMPARE(correct(gray(QSize(50, 40)), none, s).pixelColor(0, 0).red(), 128);   // 全关:不变
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(LensCorrection, LensCorrectionTest)
#include "LensCorrectionTest.moc"
