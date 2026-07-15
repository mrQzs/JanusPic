// O1:缩略图解码瞬时失败(文件被锁/网络抖动/OOM)后,ThumbnailModel 须清在飞
// 登记并【定时自动】有限重试——旧行为是首次失败即永久空白、本会话再不请求。
// 用例只做一次初始 data() 请求,其余重试由模型内定时器驱动(不靠视图重绘),
// 以真实验证空闲视图上的自愈。
#include "ThumbnailModel.h"

#include "janus/core/IImageSource.h"

#include <QtTest>
#include <QGuiApplication>
#include <QImage>
#include <QPixmap>
#include <QVariant>

#include <atomic>
#include <memory>

using namespace janus;

namespace {

class OkStream : public core::IImageStream {
public:
    QSize  size() const noexcept override { return {24, 24}; }
    QImage readFrame(int) override {
        QImage img(24, 24, QImage::Format_RGB32);
        img.fill(Qt::cyan);
        return img;
    }
};

// open() 恒失败并计数(worker 线程调用 → atomic)。
class CountingFailRegistry : public core::IImageSourceRegistry {
public:
    std::atomic<int> openCount{0};
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        openCount.fetch_add(1, std::memory_order_relaxed);
        return nullptr;
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("counting-fail")}; }
};

// 前 failFirst 次失败、之后成功:模拟瞬时故障后恢复。
class FlakyRegistry : public core::IImageSourceRegistry {
public:
    explicit FlakyRegistry(int failFirst) : m_failFirst(failFirst) {}
    std::atomic<int> openCount{0};
    void registerSource(std::shared_ptr<core::IImageSource>) override {}
    std::unique_ptr<core::IImageStream> open(const QString&) override {
        const int n = openCount.fetch_add(1, std::memory_order_relaxed);
        return (n < m_failFirst) ? nullptr
                                 : std::unique_ptr<core::IImageStream>(new OkStream);
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("png")}; }
    QStringList sourceNames() const override { return {QStringLiteral("flaky")}; }
private:
    int m_failFirst;
};

// 一轮完整重试序列的等待上限(初次 + 至多 kMaxThumbRetries-1 次定时重试 + 余量)。
int retryWindowMs() {
    return ui::ThumbnailModel::kMaxThumbRetries * ui::ThumbnailModel::kRetryDelayMs
         + 1000;
}

}  // namespace

class ThumbnailModelTest : public QObject {
    Q_OBJECT
private slots:
    // 持续失败:一次初始请求后,定时器自动把 open 驱动到恰 kMaxThumbRetries 次
    // 即止损——空闲视图(不再调 data())也会重试,但不无限重解。
    void boundedRetryStopsAtCap() {
        CountingFailRegistry reg;
        ui::ThumbnailModel model(&reg);
        model.setPaths({QStringLiteral("bad.png")});
        model.data(model.index(0), Qt::DecorationRole);   // 仅一次初始请求
        QTest::qWait(retryWindowMs());
        QCOMPARE(reg.openCount.load(), ui::ThumbnailModel::kMaxThumbRetries);
        // 再等一轮:确认止损后不再有定时器继续重解。
        QTest::qWait(retryWindowMs());
        QCOMPARE(reg.openCount.load(), ui::ThumbnailModel::kMaxThumbRetries);
    }

    // 瞬时失败后自动恢复:失败次数 < 上限,定时重试内成功交付缩略图(非永久空白)。
    void transientFailureRecoversWithinCap() {
        FlakyRegistry reg(ui::ThumbnailModel::kMaxThumbRetries - 1);
        ui::ThumbnailModel model(&reg);
        model.setPaths({QStringLiteral("flaky.png")});
        model.data(model.index(0), Qt::DecorationRole);   // 仅一次初始请求
        QTest::qWait(retryWindowMs());
        const QPixmap pm =
            model.data(model.index(0), Qt::DecorationRole).value<QPixmap>();
        QVERIFY(!pm.isNull());   // 自动重试后成功交付
    }

    // 换目录(setPaths)重置失败预算:耗尽预算的路径切走再切回后可再解满额。
    void setPathsResetsFailBudget() {
        CountingFailRegistry reg;
        ui::ThumbnailModel model(&reg);
        model.setPaths({QStringLiteral("bad.png")});
        model.data(model.index(0), Qt::DecorationRole);
        QTest::qWait(retryWindowMs());
        QCOMPARE(reg.openCount.load(), ui::ThumbnailModel::kMaxThumbRetries);

        model.setPaths({QStringLiteral("other.png")});   // 切走
        model.setPaths({QStringLiteral("bad.png")});      // 切回:预算应已清
        model.data(model.index(0), Qt::DecorationRole);
        QTest::qWait(retryWindowMs());
        QCOMPARE(reg.openCount.load(), 2 * ui::ThumbnailModel::kMaxThumbRetries);
    }
};

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    ThumbnailModelTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "ThumbnailModelTest.moc"
