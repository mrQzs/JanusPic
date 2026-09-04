// R1/T4.4(规划R1):ThumbnailLoader 代际守卫——clearPending() 只能丢弃
// 排队未启动的任务,在跑任务完成后仍会 emit ready:换目录瞬间旧目录的
// 缩略图可能回投到新目录网格(DocumentSession/BrowseModel 均有代际防护,
// 此处此前缺位)。

#include "ThumbnailLoader.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>

#include <atomic>
#include <stdexcept>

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

// open() 恒失败:验证失败路径必发 failed(不发 ready)。
class FailingThumbRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return nullptr;   // 打不开(文件锁/损坏/瞬时故障)
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("failing-thumb")}; }
};

class ThrowingThumbStream : public core::IImageStream {
public:
    QSize size() const noexcept override { return {32, 32}; }
    QImage readFrame(int) override { throw std::runtime_error("decode failed"); }
};

class ThrowingThumbRegistry : public core::IImageSourceRegistry {
public:
    explicit ThrowingThumbRegistry(bool throwOnOpen) : m_throwOnOpen(throwOnOpen) {}
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        if (m_throwOnOpen) throw std::runtime_error("open failed");
        return std::make_unique<ThrowingThumbStream>();
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {QStringLiteral("throwing-thumb")}; }
private:
    bool m_throwOnOpen = false;
};

class HugeFallbackStream : public core::IImageStream {
public:
    explicit HugeFallbackStream(std::atomic<bool>* decoded) : m_decoded(decoded) {}
    QSize size() const noexcept override { return {12000, 9000}; }
    QImage readFrame(int) override {
        m_decoded->store(true);
        return QImage(1, 1, QImage::Format_RGB32);
    }
private:
    std::atomic<bool>* m_decoded;
};

class HugeFallbackRegistry : public core::IImageSourceRegistry {
public:
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        return std::make_unique<HugeFallbackStream>(&decoded);
    }
    QStringList supportedExtensions() const override { return {}; }
    QStringList sourceNames() const override { return {}; }
    std::atomic<bool> decoded{false};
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

    // R1/T2.6:真实源走解码级降采样且保比例(setScaledSize 不保比例,
    // 直传 edge×edge 会拉方——本用例钉纵横比)。
    void scaledDecodeKeepsAspectRatio() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString path = QDir(tmp.path()).absoluteFilePath(QStringLiteral("w.jpg"));
        {
            QImage img(1600, 1200, QImage::Format_RGB32);
            img.fill(Qt::darkGreen);
            QVERIFY(img.save(path, "JPG"));
        }
        janus::base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                                     QStringLiteral("ThumbScaled"));
        core::CoreContext ctx(&janus::base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::ThumbnailLoader loader(ctx.imageSources());
        QSignalSpy spy(&loader, &ui::ThumbnailLoader::ready);
        loader.request(path, 64);
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 5000);
        const QImage thumb = spy.at(0).at(1).value<QImage>();
        QCOMPARE(thumb.size(), QSize(64, 48));   // 4:3 保持,不拉方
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

    // O1:解码失败(open 返回空)必发 failed、不发 ready——否则模型无从得知
    // 失败、在飞登记永不清除,该格永久空白(本会话再不重试)。
    void failedDecodeEmitsFailedNotReady() {
        FailingThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy readySpy(&loader, &ui::ThumbnailLoader::ready);
        QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
        QVERIFY(readySpy.isValid() && failedSpy.isValid());

        loader.request(QStringLiteral("locked.png"), 32);
        QTRY_COMPARE_WITH_TIMEOUT(failedSpy.count(), 1, 5000);
        QCOMPARE(failedSpy.at(0).at(0).toString(), QStringLiteral("locked.png"));
        QCOMPARE(readySpy.count(), 0);   // 失败不误发 ready
    }

    // 换目录后旧代失败回投同样丢弃(不误发 failed 到新代)。
    void staleGenerationDoesNotEmitFailed() {
        FailingThumbRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
        loader.request(QStringLiteral("old/x.png"), 32);
        loader.clearPending();          // 立即换目录:旧任务回投须按代际丢弃
        QTest::qWait(200);
        QCOMPARE(failedSpy.count(), 0);
    }

    void exceptionsBecomeFailedSignal() {
        for (const bool throwOnOpen : {true, false}) {
            ThrowingThumbRegistry reg(throwOnOpen);
            ui::ThumbnailLoader loader(&reg);
            QSignalSpy readySpy(&loader, &ui::ThumbnailLoader::ready);
            QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
            loader.request(throwOnOpen ? QStringLiteral("throw-open.png")
                                       : QStringLiteral("throw-read.png"), 32);
            QTRY_COMPARE_WITH_TIMEOUT(failedSpy.count(), 1, 5000);
            QCOMPARE(readySpy.count(), 0);
        }
    }

    void hugeDefaultScaledPathFailsBeforeFullDecode() {
        HugeFallbackRegistry reg;
        ui::ThumbnailLoader loader(&reg);
        QSignalSpy failedSpy(&loader, &ui::ThumbnailLoader::failed);
        loader.request(QStringLiteral("huge.unspecialized"), 64);
        QTRY_COMPARE_WITH_TIMEOUT(failedSpy.count(), 1, 5000);
        QVERIFY(!reg.decoded.load());
    }
};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    ThumbnailLoaderTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ThumbnailLoaderTest.moc"
