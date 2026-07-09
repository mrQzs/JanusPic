// R1/T4.2(规划R1):QtImageSource 显式分配上限——此前依赖 Qt 默认
// allocation limit(数值随 Qt 版本可变,PdfBuilder 注释即依赖该隐式行为),
// 显式化为源内常量(默认 512MB)并留测试缝(静态可缩,直测拒绝路径)。

#include "QtImageSource.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>

using namespace janus;

class QtImageSourceTest : public QObject {
    Q_OBJECT
private slots:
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

    // 超过上限的图拒绝解码(open 返回 nullptr → registry 回退语义);
    // 恢复默认后同图可解——证明拒绝确由本上限造成。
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

        core::QtImageSource::setAllocationLimitMbForTest(50);   // 137MB > 50MB
        QVERIFY2(!src.open(path), "超限图应拒绝解码(回退语义)");

        core::QtImageSource::setAllocationLimitMbForTest(512);  // 恢复默认
        auto stream = src.open(path);
        QVERIFY2(stream != nullptr, "默认上限下同图应可解");
        QCOMPARE(stream->size(), QSize(6000, 6000));
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QtImageSourceTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "QtImageSourceTest.moc"
