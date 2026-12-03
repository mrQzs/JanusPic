// F18 片1:动画探测单元测试——probeAnimation 决定打开文件走 QMovie 动画
// 通道还是静态通道。核心回归点:qgif 的 imageCount() 全文件扫描已替换为
// 「结构化图像描述符计数」——零像素解码,第二个**完整可读**描述符即早退,
// 行走受 32MB 字节预算约束(技术审核 2026-07-09「大 GIF 卡 UI」项;设计
// §3.2 与二审高5/中1);单帧 GIF 必须保持静态判定(可编辑行为不变)。

#include "AnimationProbe.h"

#include "AnimFixtures.h"
#include "ApngFixtures.h"

#include <QDir>
#include <QImage>
#include <QImageReader>
#include <QTemporaryDir>
#include <QtTest>

using janus::ui::AnimProbe;
using janus::ui::probeAnimation;

class AnimationProbeTest : public QObject {
    Q_OBJECT

private slots:
    void multiFrameGifIsMovieBacked() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = animfx::writeAnimGif(QDir(tmp.path()));
        QVERIFY(!path.isEmpty());
        QCOMPARE(probeAnimation(path), AnimProbe::QMovieBacked);
    }

    void singleFrameGifIsStatic() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = animfx::writeSingleGif(QDir(tmp.path()));
        QVERIFY(!path.isEmpty());
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void staticWebpIsStatic() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage img(2, 2, QImage::Format_ARGB32);
        img.fill(Qt::red);
        const QString path = QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("static.webp"));
        QVERIFY(img.save(path, "WEBP"));
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void animatedWebpIsMovieBacked() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = animfx::writeAnimatedWebp(QDir(tmp.path()));
        QVERIFY2(!path.isEmpty(), "动画 WebP 夹具组装失败(qwebp 编码不可用?)");
        // 夹具自检:容器须被 qwebp 认作 2 帧动画,坏夹具在此报明确失败。
        QImageReader probe(path);
        QVERIFY2(probe.supportsAnimation(), "夹具未被识别为动画 WebP");
        QCOMPARE(probe.imageCount(), 2);
        QCOMPARE(probeAnimation(path), AnimProbe::QMovieBacked);
    }

    void staticPngIsStatic() {
        // 片3c:png 走块边界 acTL 嗅探——静态 PNG 无 acTL,判静态
        // (嗅探只 seek 块头,代价可忽略,见设计 §3.3)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage img(2, 2, QImage::Format_ARGB32);
        img.fill(Qt::blue);
        const QString path = QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("a.png"));
        QVERIFY(img.save(path, "PNG"));
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void apngExtensionWithStaticPngIsStatic() {
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage img(2, 2, QImage::Format_ARGB32);
        img.fill(Qt::green);
        const QString path = QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("a.apng"));
        QVERIFY(img.save(path, "PNG"));
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void apngDetectedUnderBothExtensions() {
        // 片3c:真 APNG(含 acTL)在 .apng 与 .png 后缀下都判组帧器通道。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QByteArray apng = apngfx::buildApng(
            {1, 1},
            {apngfx::FrameSpec{apngfx::solid(1, 1, Qt::white)},
             apngfx::FrameSpec{apngfx::solid(1, 1, Qt::black)}},
            /*defaultImageInAnimation=*/true);
        QVERIFY(!apng.isEmpty());
        const QString asApng = animfx::writeBytes(
            QDir(tmp.path()), QStringLiteral("a.apng"),
            apng.constData(), size_t(apng.size()));
        const QString asPng = animfx::writeBytes(
            QDir(tmp.path()), QStringLiteral("a.png"),
            apng.constData(), size_t(apng.size()));
        QCOMPARE(probeAnimation(asApng), AnimProbe::ApngBacked);
        QCOMPARE(probeAnimation(asPng), AnimProbe::ApngBacked);
    }

    void pngContentNamedGifIsStatic() {
        // 错后缀:QImageReader 内容嗅探为 png → supportsAnimation false → 静态。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QImage img(2, 2, QImage::Format_ARGB32);
        img.fill(Qt::yellow);
        const QString path = QDir(tmp.path()).absoluteFilePath(
            QStringLiteral("fake.gif"));
        QVERIFY(img.save(path, "PNG"));
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void missingFileIsStatic() {
        QCOMPARE(probeAnimation(QStringLiteral("Z:/no/such/file.gif")),
                 AnimProbe::None);
    }

    void gifWithHugeCommentBetweenFramesIsMovieBacked() {
        // 帧间 ~255KB comment 扩展(一审中7 场景):结构行走须按子块长度
        // 跳过并正确数到第二描述符,不受扩展块体积影响。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QByteArray gif(reinterpret_cast<const char*>(animfx::kAnimGif),
                       int(sizeof(animfx::kAnimGif)));
        const QByteArray gce("\x21\xF9", 2);
        const int firstGce  = gif.indexOf(gce);
        const int secondGce = gif.indexOf(gce, firstGce + 2);
        QVERIFY(firstGce >= 0 && secondGce > firstGce);
        QByteArray comment;
        comment += '\x21'; comment += '\xFE';               // Comment Extension
        for (int i = 0; i < 1000; ++i) {
            comment += '\xFF';
            comment += QByteArray(255, 'x');
        }
        comment += char(0x00);                              // 子块链终止
        gif.insert(secondGce, comment);
        const QString path = animfx::writeBytes(
            QDir(tmp.path()), QStringLiteral("bigext.gif"),
            gif.constData(), size_t(gif.size()));
        QVERIFY(!path.isEmpty());
        QCOMPARE(probeAnimation(path), AnimProbe::QMovieBacked);
    }

    void truncatedGifFallsToStatic() {
        // 截断在第二帧描述符之前:数不满 2 → 静态回退(损坏文件不进动画通道)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = animfx::writeBytes(
            QDir(tmp.path()), QStringLiteral("trunc.gif"),
            animfx::kAnimGif, 30);
        QVERIFY(!path.isEmpty());
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void bareSecondDescriptorIsStatic() {
        // 二审中1:合法单帧去 trailer 后追加裸 0x2C——第二描述符残缺,
        // 必须完整验证后才计数,不得判为动画(否则损坏单帧 GIF 进 QMovie
        // 通道并清撤销基态)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QByteArray gif(reinterpret_cast<const char*>(animfx::kSingleGif),
                       int(sizeof(animfx::kSingleGif)));
        gif.chop(1);                                    // 去 0x3B trailer
        gif += '\x2C';                                  // 裸描述符标记
        const QString path = animfx::writeBytes(
            QDir(tmp.path()), QStringLiteral("bare2c.gif"),
            gif.constData(), size_t(gif.size()));
        QVERIFY(!path.isEmpty());
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void probeBudgetExceededFallsToStatic() {
        // 二审高5:行走字节预算——注入极小预算,多帧 GIF 在数满 2 个描述符
        // 前超限 → 按静态取舍(不卡 GUI 线程);恢复默认后仍判动画。
        // 三审低2:守卫恢复,中途断言失败不得污染后续用例。
        struct BudgetGuard {
            ~BudgetGuard() { janus::ui::setGifProbeBudgetForTest(0); }
        } guard;
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        const QString path = animfx::writeAnimGif(QDir(tmp.path()));
        QVERIFY(!path.isEmpty());
        janus::ui::setGifProbeBudgetForTest(24);        // 不足首帧行走
        QCOMPARE(probeAnimation(path), AnimProbe::None);
        janus::ui::setGifProbeBudgetForTest(0);         // 恢复默认 32MB
        QCOMPARE(probeAnimation(path), AnimProbe::QMovieBacked);
    }

    void dataLessSecondFrameIsStatic() {
        // 三审中5:第二描述符结构完整但零图像数据(幻影帧)——不得计数,
        // 保持静态(QMovie 播不出第二帧,却会清撤销基态)。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QByteArray gif(reinterpret_cast<const char*>(animfx::kSingleGif),
                       int(sizeof(animfx::kSingleGif)));
        gif.chop(1);                                    // 去 trailer
        // 完整 9B 描述符(1×1,无局部色表)+ LZW 码长 2 + 直接 0x00 终止。
        const char phantom[] = {'\x2C', 0, 0, 0, 0, 1, 0, 1, 0, 0,
                                '\x02', '\x00', '\x3B'};
        gif += QByteArray(phantom, int(sizeof(phantom)));
        const QString path = animfx::writeBytes(
            QDir(tmp.path()), QStringLiteral("phantom.gif"),
            gif.constData(), size_t(gif.size()));
        QVERIFY(!path.isEmpty());
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void outOfRangeLzwCodeSizeIsStatic() {
        // 四审中3:GIF89a 最小码长规范范围 [2,8]——lzwMin=1 的结构完整
        // 第二描述符(带非空数据)不得计为动画帧。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QByteArray gif(reinterpret_cast<const char*>(animfx::kSingleGif),
                       int(sizeof(animfx::kSingleGif)));
        gif.chop(1);                                    // 去 trailer
        const char bogus[] = {'\x2C', 0, 0, 0, 0, 1, 0, 1, 0, 0,
                              '\x01',                    // lzwMin=1 越界
                              '\x02', '\x44', '\x01',    // 非空数据子块
                              '\x00', '\x3B'};
        gif += QByteArray(bogus, int(sizeof(bogus)));
        const QString path = animfx::writeBytes(
            QDir(tmp.path()), QStringLiteral("lzw1.gif"),
            gif.constData(), size_t(gif.size()));
        QVERIFY(!path.isEmpty());
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }

    void tinySubBlockFloodHitsIterationBudget() {
        // 三审高3:32MB 字节预算挡不住千万级 1 字节子块的小 IO 风暴——
        // 600KB 的 30 万个 1B 子块(≈60 万次迭代)必须触发迭代数预算,
        // 按静态取舍返回而非行走完毕。
        QTemporaryDir tmp; QVERIFY(tmp.isValid());
        QByteArray gif(reinterpret_cast<const char*>(animfx::kAnimGif),
                       int(sizeof(animfx::kAnimGif)));
        const QByteArray gce("\x21\xF9", 2);
        const int firstGce  = gif.indexOf(gce);
        const int secondGce = gif.indexOf(gce, firstGce + 2);
        QVERIFY(secondGce > firstGce);
        QByteArray flood;
        flood += '\x21'; flood += '\xFE';               // Comment Extension
        flood += QByteArray(300000 * 2, '\x01');        // len=1,数据 0x01,循环
        flood += '\x00';
        // [01 01] 重复:每对=1B 长度 + 1B 数据。上行直接铺 0x01 恰好构成
        // 30 万个「长度1+数据0x01」子块对。
        gif.insert(secondGce, flood);
        const QString path = animfx::writeBytes(
            QDir(tmp.path()), QStringLiteral("flood.gif"),
            gif.constData(), size_t(gif.size()));
        QVERIFY(!path.isEmpty());
        QCOMPARE(probeAnimation(path), AnimProbe::None);
    }
};

#include "SuiteRunner.h"
JANUS_TEST_GUILESS_MAIN(AnimationProbe, AnimationProbeTest)
#include "AnimationProbeTest.moc"
