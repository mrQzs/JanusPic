// R1/T4.4(规划R1):ThumbnailLoader 代际守卫——clearPending() 只能丢弃
// 排队未启动的任务,在跑任务完成后仍会 emit ready:换目录瞬间旧目录的
// 缩略图可能回投到新目录网格(DocumentSession/BrowseModel 均有代际防护,
// 此处此前缺位)。

#include "ThumbnailLoader.h"

#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QCoreApplication>
#include <QImage>
#include <QSignalSpy>
#include <QThread>

using namespace janus;

namespace {

class SlowThumbStream : public core::IImageStream {
public:
    QSize  size() const noexcept override { return {32, 32}; }
    QImage readFrame(int) override {
        QThread::msleep(60);
        QImage img(32, 32, QImage::Format_RGB32);
        img.fill(Qt::yellow);
        return img;
    }
};

class SlowThumbRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<SlowThumbStream>();
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("slow-thumb")}; }
};

}  // namespace

class ThumbnailLoaderTest : public QObject {
    Q_OBJECT
private slots:
    // 换目录(clearPending)后,旧代在跑任务完成不得回投;新代请求正常。
    void staleGenerationDoesNotEmitAfterClear() {
        SlowThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy spy(&loader, &ui::ThumbnailLoader::ready);
        QVERIFY(spy.isValid());

        loader.request(QStringLiteral("old/a.png"), 64);
        QTest::qWait(10);          // worker 已开跑(60ms 睡眠中)
        loader.clearPending();     // 换目录

        QTest::qWait(200);         // 越过旧任务完成点
        QCOMPARE(spy.count(), 0);  // 旧代不回投

        loader.request(QStringLiteral("new/b.png"), 64);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("new/b.png"));
    }

    // 同代正常路径回归:请求→回投一次,尺寸按长边缩。
    void normalRequestEmitsScaledThumb() {
        SlowThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy spy(&loader, &ui::ThumbnailLoader::ready);

        loader.request(QStringLiteral("c.png"), 16);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
        const QImage thumb = spy.at(0).at(1).value<QImage>();
        QVERIFY(!thumb.isNull());
        QVERIFY(thumb.width() <= 16 && thumb.height() <= 16);
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    ThumbnailLoaderTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ThumbnailLoaderTest.moc"
