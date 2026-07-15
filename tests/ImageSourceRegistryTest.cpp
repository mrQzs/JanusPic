// 审查 H4 片3:ImageSourceRegistry::open 的每源异常隔离——一个源(第三方编解码)在
// canHandle/open 抛异常不得中断对后续源的探测、也不得穿透 open 逃入调用方(解码线程)。
#include "ImageSourceRegistry.h"

#include <QtTest>
#include <QImage>

#include <memory>
#include <stdexcept>

using namespace janus::core;

namespace {

class GoodStream final : public IImageStream {
public:
    QSize  size() const noexcept override { return {4, 4}; }
    QImage readFrame(int) override {
        QImage i(4, 4, QImage::Format_RGB32);
        i.fill(Qt::red);
        return i;
    }
};

// 高优先级、canHandle 即抛——registry 先试它,异常须被隔离后继续下一源。
class ThrowingSource final : public IImageSource {
public:
    bool canHandle(const QByteArray&, const QString&) const override {
        throw std::runtime_error("canHandle boom");
    }
    std::unique_ptr<IImageStream> open(const QString&) override { return nullptr; }
    QStringList supportedExtensions() const override { return {QStringLiteral("x")}; }
    int         priority() const override { return 100; }
    QString     name() const override { return QStringLiteral("throwing"); }
};

class GoodSource final : public IImageSource {
public:
    bool canHandle(const QByteArray&, const QString&) const override { return true; }
    std::unique_ptr<IImageStream> open(const QString&) override {
        return std::make_unique<GoodStream>();
    }
    QStringList supportedExtensions() const override { return {QStringLiteral("y")}; }
    int         priority() const override { return 0; }
    QString     name() const override { return QStringLiteral("good"); }
};

}  // namespace

class ImageSourceRegistryTest : public QObject {
    Q_OBJECT
private slots:
    // 高优先级源抛异常→隔离→探测继续到下一(好)源并接管。
    void openSkipsThrowingSourceAndTriesNext() {
        ImageSourceRegistry reg;
        reg.registerSource(std::make_shared<ThrowingSource>());
        reg.registerSource(std::make_shared<GoodSource>());
        auto stream = reg.open(QStringLiteral("whatever.png"));
        QVERIFY(stream != nullptr);           // 坏源被跳过、好源接管,不崩不穿透
        QCOMPARE(stream->size(), QSize(4, 4));
    }

    // 仅有一个抛异常的源→open 返回 nullptr(不崩)。
    void openReturnsNullWhenOnlySourceThrows() {
        ImageSourceRegistry reg;
        reg.registerSource(std::make_shared<ThrowingSource>());
        QVERIFY(reg.open(QStringLiteral("whatever.png")) == nullptr);
    }
};

QTEST_MAIN(ImageSourceRegistryTest)
#include "ImageSourceRegistryTest.moc"
