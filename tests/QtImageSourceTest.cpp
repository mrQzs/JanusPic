// R1/T4.2(规划R1):QtImageSource 显式分配上限——此前依赖 Qt 默认
// allocation limit(数值随 Qt 版本可变,PdfBuilder 注释即依赖该隐式行为),
// 显式化为源内常量(默认 512MB)并留测试缝(静态可缩,直测拒绝路径)。

#include "QtImageSource.h"
#include "ImageSourceRegistry.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QThread>

using namespace janus;

class QtImageSourceTest : public QObject {
    Q_OBJECT
private slots:
    // F19 §3.3(记忆 imagesource-registry-fallback-bypasses-guards):
    // 带护栏专用源的扩展名必须从本源排除——专用源安全拒绝(超限/坏档)
    // 后 registry 会回退到本源,经 Qt 插件用原始文件**无护栏**重开。
    // svg/svgz 为 P37 已修的真实回退面;heic/heif/hif/avif 为防御性排除
    // (当前 Qt 无对应插件,QImageReader 本就不报——此用例锁「将来装了
    // 插件也不得上报」的契约,失败即提示护栏被绕)。
    void excludesGuardedFormats() {
        core::QtImageSource src;
        const QStringList exts = src.supportedExtensions();
        for (const char* guarded :
             {"svg", "svgz", "heic", "heif", "hif", "avif", "jxl", "tga"})
            QVERIFY2(!exts.contains(QLatin1String(guarded)),
                     qPrintable(QStringLiteral("护栏格式 %1 泄漏进 Qt 兜底面")
                                    .arg(QLatin1String(guarded))));
        // 常规格式仍在(排除逻辑不能误伤)。
        QVERIFY(exts.contains(QStringLiteral("png")));
        QVERIFY(exts.contains(QStringLiteral("jpg")));
    }

    void advertisesApngAlongsidePng() {
        core::QtImageSource src;
        const QStringList exts = src.supportedExtensions();
        QVERIFY(exts.contains(QStringLiteral("png")));
        QVERIFY(exts.contains(QStringLiteral("apng")));
        QVERIFY(src.canHandle(QByteArray(), QStringLiteral("sample.apng")));
        QVERIFY(!src.canHandle(QByteArray(), QStringLiteral("sample.heic")));
        QVERIFY(!src.canHandle(QByteArray(), QStringLiteral("sample.svg")));
    }

    // R1/T2.3 Codex 复核(中):EXIF orientation 90/270 下,读头 size() 是
    // 未变换尺寸而 readFrame(autoTransform)输出已旋——stream->size() 必须
    // 与实际帧一致,否则 chooseTarget/fullSize 用错轴。自洽断言:声明尺寸
    // ==解码尺寸(orientation 6 样张:640×480 源→480×640 显示)。
    void headerSizeMatchesAutoTransformedFrame() {
        const QString path = QFileInfo(QStringLiteral(__FILE__))
                                 .dir().absoluteFilePath(QStringLiteral("../PicTest/10-exif.jpg"));
        if (!QFile::exists(path)) QSKIP("PicTest/10-exif.jpg 样张缺失");
        core::QtImageSource src;
        auto stream = src.open(path);
        QVERIFY(stream != nullptr);
        const QImage frame = stream->readFrame(0);
        QVERIFY(!frame.isNull());
        QCOMPARE(stream->size(), frame.size());          // 自洽:任意 orientation 成立
        QCOMPARE(stream->size(), QSize(480, 640));       // orientation 6:宽高互换
    }

    // R1/T2.3:readFrameScaled 输出目标尺寸(JPEG 经 setScaledSize DCT 路径)。
    void readFrameScaledHitsTarget() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("scale.jpg"));
        {
            QImage img(1600, 1200, QImage::Format_RGB32);
            img.fill(Qt::darkCyan);
            QVERIFY(img.save(path, "JPG"));
        }
        core::QtImageSource src;
        auto stream = src.open(path);
        QVERIFY(stream != nullptr);
        const QImage scaled = stream->readFrameScaled(0, QSize(400, 300));
        QCOMPARE(scaled.size(), QSize(400, 300));
        // 空 target 等价全尺寸
        QCOMPARE(stream->readFrameScaled(0, QSize()).size(), QSize(1600, 1200));
    }

    // R1/T6.2(设计门二审采纳):三分支契约收口进实现——此前 override
    // 直喂 setScaledSize(不保比例不禁放大),靠调用方自觉传保比例 target。
    void readFrameScaledKeepsAspectRatio() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("ar.png"));
        {
            QImage img(400, 200, QImage::Format_RGB32);
            img.fill(Qt::darkMagenta);
            QVERIFY(img.save(path, "PNG"));
        }
        core::QtImageSource src;
        auto stream = src.open(path);
        QVERIFY(stream != nullptr);
        // 非保比例 target:400×200 → {100,100} 须出 100×50(直喂会变形成 100×100)
        QCOMPARE(stream->readFrameScaled(0, QSize(100, 100)).size(), QSize(100, 50));
    }

    // T6.2 Codex 复核(中):setScaledSize 期望变换前轴向(autoTransform
    // 在 read() 末尾才旋转),bounded 按显示轴向算好后 90/270 源须转回
    // 原始轴向喂——否则输出被旋成 target 的转置(120×90 而非 90×120)。
    void readFrameScaledRespectsExifAxis() {
        const QString path = QFileInfo(QStringLiteral(__FILE__))
                                 .dir().absoluteFilePath(QStringLiteral("../PicTest/10-exif.jpg"));
        if (!QFile::exists(path)) QSKIP("PicTest/10-exif.jpg 样张缺失");
        core::QtImageSource src;
        auto stream = src.open(path);
        QVERIFY(stream != nullptr);
        QCOMPARE(stream->size(), QSize(480, 640));   // orientation 6:显示轴向
        // 显示轴向 480×640 → {120,120} 保比例 = 90×120(输出为显示轴向)。
        QCOMPARE(stream->readFrameScaled(0, QSize(120, 120)).size(), QSize(90, 120));
    }

    void readFrameScaledNeverUpscales() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("up.png"));
        {
            QImage img(400, 200, QImage::Format_RGB32);
            img.fill(Qt::darkYellow);
            QVERIFY(img.save(path, "PNG"));
        }
        core::QtImageSource src;
        auto stream = src.open(path);
        QVERIFY(stream != nullptr);
        // 放大 target 等价 readFrame(原尺寸,不放大不多分配)
        QCOMPARE(stream->readFrameScaled(0, QSize(800, 800)).size(), QSize(400, 200));
    }

    // R1/T4.2:错后缀图按魔数认领(原 OpenCV 兜底职责,其禁用注册后由
    // 主源接住;QImageReader 内容探测自动识别真实格式)。
    void magicSniffHandlesWrongExtension() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("photo.unknown"));
        {
            QImage img(96, 64, QImage::Format_RGB32);
            img.fill(QColor(48, 96, 160));
            QVERIFY(img.save(path, "PNG"));
        }
        QByteArray magic;
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::ReadOnly));
            magic = f.read(64);
        }
        core::QtImageSource src;
        QVERIFY2(src.canHandle(magic, path), "PNG 魔数应被主源认领(错后缀兜底)");
        auto stream = src.open(path);
        QVERIFY(stream != nullptr);
        QCOMPARE(stream->size(), QSize(96, 64));
        // 反例:非图像字节不误认领
        QVERIFY(!src.canHandle(QByteArray("not-an-image"), path));
    }

    // 超过上限的图拒绝解码。R1/T2.2 读头化后语义:open 读头成功(读头不
    // 分配全图,不受 allocationLimit 拦截),readFrame 解码时拒绝出空帧
    // → DocumentSession 走错误态+负缓存;恢复默认后同流可解。
    void allocationLimitRejectsOversizedDecode() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        // 6000×6000 ARGB32 解码需 ~137MB;PNG 全色落盘仅数十 KB。
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("big.png"));
        {
            QImage img(6000, 6000, QImage::Format_RGB32);
            img.fill(Qt::darkGreen);
            QVERIFY(img.save(path, "PNG"));
        }
        core::QtImageSource src;

        auto stream = src.open(path);
        QVERIFY2(stream != nullptr, "读头应成功(不分配全图)");
        QCOMPARE(stream->size(), QSize(6000, 6000));   // 声明尺寸随读头可得

        core::QtImageSource::setAllocationLimitMbForTest(50);   // 137MB > 50MB
        QVERIFY2(stream->readFrame(0).isNull(), "超限解码应拒绝(空帧→错误态)");

        core::QtImageSource::setAllocationLimitMbForTest(512);  // 恢复默认
        const QImage full = stream->readFrame(0);
        QVERIFY2(!full.isNull(), "默认上限下同流应可解");
        QCOMPARE(full.size(), QSize(6000, 6000));
    }

    // R1/T2.2:open 只读头不解码——用「读头远快于解码」的量级差断言
    //(6000×6000 PNG 全解数百 ms,读头 ms 级;阈值 80ms 留 CI 抖动余量)。
    void openIsHeaderOnlyAndFast() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("hdr.png"));
        {
            QImage img(6000, 6000, QImage::Format_RGB32);
            img.fill(Qt::darkBlue);
            QVERIFY(img.save(path, "PNG"));
        }
        core::QtImageSource src;
        QElapsedTimer t;
        t.start();
        auto stream = src.open(path);
        const qint64 ms = t.elapsed();
        QVERIFY(stream != nullptr);
        QVERIFY2(ms < 80, qPrintable(QStringLiteral("open 耗时 %1ms:疑似仍全解").arg(ms)));
    }

    void registryPrimedOpenDecodesAndReleasesHandleForOverwriteAndFallback() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        core::ImageSourceRegistry reg;
        reg.registerSource(std::make_shared<core::QtImageSource>());

        // 1) PNG + JPEG through ImageSourceRegistry primed QFile reuse + repeat read + overwrite after read
        const QString pngPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("primed.png"));
        const QString jpgPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("primed.jpg"));
        {
            QImage img(320, 240, QImage::Format_RGB32);
            img.fill(QColor(12, 140, 220));
            QVERIFY(img.save(pngPath, "PNG"));
            QVERIFY(img.save(jpgPath, "JPG"));
        }
        {
            auto pngStream = reg.open(pngPath);
            QVERIFY(pngStream != nullptr);
            QCOMPARE(pngStream->size(), QSize(320, 240));
            const QImage first = pngStream->readFrame(0);
            QCOMPARE(first.size(), QSize(320, 240));
            // Primed QFile handle must be closed after first read, allowing file deletion while stream lives.
            QVERIFY2(QFile::remove(pngPath), "primed QFile handle leaked open after first readFrame");
            // Subsequent read on deleted file returns null cleanly.
            QVERIFY(pngStream->readFrame(0).isNull());
        }
        {
            auto jpgStream = reg.open(jpgPath);
            QVERIFY(jpgStream != nullptr);
            QCOMPARE(jpgStream->readFrameScaled(0, QSize(160, 120)).size(), QSize(160, 120));
            QCOMPARE(jpgStream->readFrame(0).size(), QSize(320, 240));
        }

        // 2) Cross-thread open -> readFrame must release the primed QFile handle immediately
        //    so Windows QSaveFile::commit() atomic replace succeeds while stream stays alive.
        {
            auto crossStream = reg.open(jpgPath);
            QVERIFY(crossStream != nullptr);
            QImage crossDecoded;
            std::unique_ptr<QThread> worker(QThread::create([&] {
                crossDecoded = crossStream->readFrame(0);
            }));
            worker->start();
            QVERIFY(worker->wait(5000));
            QCOMPARE(crossDecoded.size(), QSize(320, 240));

            QSaveFile atomicReplace(jpgPath);
            QVERIFY(atomicReplace.open(QIODevice::WriteOnly));
            QImage replacement(160, 120, QImage::Format_RGB32);
            replacement.fill(QColor(220, 80, 30));
            QVERIFY(replacement.save(&atomicReplace, "JPG"));
            QVERIFY2(atomicReplace.commit(),
                     "cross-thread readFrame leaked primed QFile handle and blocked QSaveFile::commit()");
            QCOMPARE(crossStream->readFrame(0).size(), QSize(160, 120));
        }

        // 3) Negative path: corrupted bytes with .png extension returns nullptr cleanly without leaking handle
        const QString badPath = QDir(tmp.path()).absoluteFilePath(QStringLiteral("corrupt.png"));
        {
            QFile bad(badPath);
            QVERIFY(bad.open(QIODevice::WriteOnly));
            bad.write("not-a-valid-png-header-at-all");
        }
        QVERIFY(reg.open(badPath) == nullptr);
        QVERIFY2(QFile::remove(badPath), "failed openWithFile leaked file handle");
    }
};

#include "SuiteRunner.h"
JANUS_SUITE_MAIN_FUNC(QtImageSource) {
    QCoreApplication app(argc, argv);
    QtImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "QtImageSourceTest.moc"
