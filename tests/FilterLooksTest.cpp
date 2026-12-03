// P19 滤镜库引擎:设计 22 款具名风格表 + 分类/副标/LUT 徽标元数据 +
// 兼容旧 6 款 + 颗粒/暗角空间效果的方向性。

#include "FilterPresets.h"

#include <QtTest>
#include <QImage>

class FilterLooksTest : public QObject {
    Q_OBJECT
private slots:
    void nameTableHasDesignLooksAndLegacy() {
        const QStringList names = filters::builtinPresetNames();
        QCOMPARE(names.size(), 28);   // 设计 22 + 兼容 6
        QCOMPARE(names.first(), QStringLiteral("CLARENDON"));
        QVERIFY(names.contains(QStringLiteral("KODAK GOLD")));
        QVERIFY(names.contains(QStringLiteral("TEAL & ORANGE")));
        QVERIFY(names.contains(QStringLiteral("REC709")));
        QVERIFY(names.contains(QStringLiteral("黑白")));   // 兼容(批处理按名调用)
    }
    void categoriesMatchDesign() {
        QCOMPARE(filters::lookCategories(),
                 (QStringList{QStringLiteral("全部"), QStringLiteral("经典"),
                              QStringLiteral("胶片"), QStringLiteral("黑白"),
                              QStringLiteral("电影"), QStringLiteral("LUT")}));
        QCOMPARE(filters::lookCategory(QStringLiteral("NOIR")),
                 QStringLiteral("黑白"));
        QCOMPARE(filters::lookCategory(QStringLiteral("CINESTILL")),
                 QStringLiteral("胶片"));
        QCOMPARE(filters::lookCategory(QStringLiteral("暖色")),
                 QStringLiteral("经典"));   // 兼容款归经典
        QVERIFY(filters::lookIsLut(QStringLiteral("K-2383")));
        QVERIFY(!filters::lookIsLut(QStringLiteral("NOIR")));
        QCOMPARE(filters::lookKeyword(QStringLiteral("CLARENDON")),
                 QStringLiteral("高对比 · 冷青"));
    }
    void legacyNamesHaveLanguageIndependentStorageKeys() {
        const QString key = QStringLiteral("@janus/filter/monochrome");
        QCOMPARE(filters::presetStorageKey(QStringLiteral("黑白")), key);
        QCOMPARE(filters::presetStorageKey(QStringLiteral("Black & White")), key);
        QCOMPARE(filters::presetStorageKey(QStringLiteral("black and white")), key);
        QCOMPARE(filters::presetNameFromStorage(key), QStringLiteral("黑白"));
        QCOMPARE(filters::presetNameFromStorage(QStringLiteral("Reverse phase")),
                 QStringLiteral("反相"));
        QCOMPARE(filters::presetStorageKey(QStringLiteral("CLARENDON")),
                 QStringLiteral("CLARENDON"));
        QVERIFY(!filters::buildPresetCube(key).isEmpty());
        QVERIFY(!filters::buildPresetCube(QStringLiteral("Invert")).isEmpty());
    }
    void designLooksProduceValidCubes() {
        // 22 款全部能生成非空 cube(LUT_3D_SIZE 头)。
        for (const QString& name : filters::builtinPresetNames()) {
            const QString cube = filters::buildPresetCube(name);
            QVERIFY2(!cube.isEmpty(), qPrintable(name));
            QVERIFY(cube.contains(QStringLiteral("LUT_3D_SIZE")));
        }
    }
    void grainAddsNoiseDeterministically() {
        QImage flat(32, 32, QImage::Format_ARGB32);
        flat.fill(QColor(128, 128, 128));
        const QImage out = filters::applyGrainVignette(flat, 100, 0);
        // 颗粒:平面出现明度差(确定性哈希,两次调用一致)。
        int diff = 0;
        for (int x = 1; x < 32; ++x)
            diff = qMax(diff, qAbs(out.pixelColor(x, 16).red()
                                   - out.pixelColor(x - 1, 16).red()));
        QVERIFY(diff > 6);
        const QImage again = filters::applyGrainVignette(flat, 100, 0);
        QCOMPARE(out, again);
    }
    void vignetteDarkensEdgesNotCenter() {
        QImage flat(64, 64, QImage::Format_ARGB32);
        flat.fill(QColor(200, 200, 200));
        const QImage out = filters::applyGrainVignette(flat, 0, 100);
        QVERIFY(qAbs(out.pixelColor(32, 32).red() - 200) <= 3);   // 中心不动
        QVERIFY(out.pixelColor(1, 1).red() < 160);                // 角落压暗
    }
    void zeroEffectsReturnOriginal() {
        QImage flat(8, 8, QImage::Format_ARGB32);
        flat.fill(QColor(90, 140, 60));
        QCOMPARE(filters::applyGrainVignette(flat, 0, 0), flat);
    }

    void lookOutputsFollowCssSemantics() {
        // 方向性 golden(直接检查 cube 网格值):NOIR 全灰、SEPIA 暖向。
        // NOIR 灰度:cube 任一网格点 r==g==b(灰度约束)。
        const QString noir = filters::buildPresetCube(QStringLiteral("NOIR"));
        const QStringList lines = noir.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        int checked = 0;
        for (const QString& line : lines) {
            const QStringList parts = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (parts.size() != 3) continue;
            bool ok1 = false, ok2 = false, ok3 = false;
            const double r = parts[0].toDouble(&ok1);
            const double g = parts[1].toDouble(&ok2);
            const double b = parts[2].toDouble(&ok3);
            if (!(ok1 && ok2 && ok3)) continue;
            QVERIFY(qAbs(r - g) < 0.01 && qAbs(g - b) < 0.01);
            if (++checked > 40) break;
        }
        QVERIFY(checked > 10);
        // SEPIA:中灰入 → 暖褐出(r>g>b)。取 cube 中间行验证暖向。
        const QString sepia = filters::buildPresetCube(QStringLiteral("SEPIA"));
        const QStringList sl = sepia.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        const QString mid = sl.at(sl.size() / 2);
        const QStringList mp = mid.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (mp.size() == 3)
            QVERIFY(mp[0].toDouble() >= mp[2].toDouble());   // r >= b 暖向
    }
    void grainVignettePreserveAlpha() {
        QImage img(8, 8, QImage::Format_ARGB32);
        img.fill(QColor(100, 100, 100, 128));
        const QImage out = filters::applyGrainVignette(img, 80, 80);
        QCOMPARE(out.pixelColor(4, 4).alpha(), 128);
        QCOMPARE(out.pixelColor(0, 0).alpha(), 128);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_APPLESS_MAIN(FilterLooks, FilterLooksTest)
#include "FilterLooksTest.moc"
