// B2 跨层放映通道端到端:eventBus 发 slideshow.requested → MainWindow
// 订阅并起 SlideshowWindow;再次请求关旧开新;空列表忽略;startIndex
// 越界/负值钳制(经 ssCounter 文本断言);worker 线程 publish 也走
// queued 转发落 UI 线程;窗口销毁后 publish 不崩。
// SlideshowWindow 是 ui 私有类(无导出符号),按 className 匹配。

#include "janus/ui/MainWindow.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"
#include "janus/core/IDocumentSession.h"
#include "janus/plugin/EventBus.h"

#include <QtTest>
#include <QApplication>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QTemporaryDir>

#include <future>
#include <memory>

using namespace janus;

namespace {

QString writePng(const QDir& dir, const QString& name) {
    QImage img(16, 16, QImage::Format_RGB32);
    img.fill(Qt::darkCyan);
    const QString p = dir.absoluteFilePath(name);
    if (!img.save(p, "PNG")) qFatal("failed to write test image: %s", qPrintable(p));
    return p;
}

QList<QWidget*> slideshowWindows(QWidget& root) {
    QList<QWidget*> out;
    const auto widgets = root.findChildren<QWidget*>();
    for (QWidget* w : widgets)
        if (QByteArray(w->metaObject()->className())
                .endsWith("SlideshowWindow"))
            out << w;
    return out;
}

QString counterText(QWidget* slideshow) {
    auto* label = slideshow->findChild<QLabel*>(QStringLiteral("ssCounter"));
    return label ? label->text() : QString();
}

void publishRequest(core::CoreContext& ctx, const QStringList& paths,
                    int startIndex = INT_MIN) {
    QVariantMap payload{{QStringLiteral("paths"), paths}};
    if (startIndex != INT_MIN)
        payload.insert(QStringLiteral("startIndex"), startIndex);
    ctx.eventBus()->publish(
        QString::fromUtf8(core::topics::kSlideshowRequested), payload);
}

}  // namespace

class SlideshowRequestE2ETest : public QObject {
    Q_OBJECT
private slots:
    void requestOpensReplacesClampsAndIgnoresEmpty() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QStringList setA{writePng(dir, QStringLiteral("a1.png")),
                               writePng(dir, QStringLiteral("a2.png"))};
        const QStringList setB{writePng(dir, QStringLiteral("b1.png")),
                               writePng(dir, QStringLiteral("b2.png"))};

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("SlideshowRequest"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        ui::MainWindow window(&ctx);
        window.resize(800, 600);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        // 越界 startIndex:钳到末张(2 张 → "2 / 2")。
        publishRequest(ctx, setA, 99);
        QTRY_COMPARE(slideshowWindows(window).size(), 1);
        QWidget* first = slideshowWindows(window).first();
        QTRY_COMPARE(counterText(first), QStringLiteral("2 / 2"));

        // 第二次请求(新列表,负 startIndex 钳到首张):关旧开新。
        publishRequest(ctx, setB, -5);
        QTRY_VERIFY([&] {
            const auto shows = slideshowWindows(window);
            return shows.size() == 1 && shows.first() != first;
        }());
        QTRY_COMPARE(counterText(slideshowWindows(window).first()),
                     QStringLiteral("1 / 2"));

        // 空列表:忽略,已开的放映窗保持。
        publishRequest(ctx, QStringList{});
        QTest::qWait(80);
        QCOMPARE(slideshowWindows(window).size(), 1);

        // worker 线程 publish:经 queued 转发仍应落 UI 线程关旧开新。
        QWidget* second = slideshowWindows(window).first();
        auto done = std::async(std::launch::async,
                               [&] { publishRequest(ctx, setA, 0); });
        done.get();
        QTRY_VERIFY([&] {
            const auto shows = slideshowWindows(window);
            return shows.size() == 1 && shows.first() != second;
        }());
        QTRY_COMPARE(counterText(slideshowWindows(window).first()),
                     QStringLiteral("1 / 2"));

        slideshowWindows(window).first()->close();
        QTRY_COMPARE(slideshowWindows(window).size(), 0);
    }

    void publishAfterWindowDestroyedIsSafe() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QDir dir(tmp.path());
        const QStringList paths{writePng(dir, QStringLiteral("c1.png"))};

        base::ConfigStore cfg(QStringLiteral("JanusPicTest"),
                              QStringLiteral("SlideshowRequestGone"));
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();

        auto window = std::make_unique<ui::MainWindow>(&ctx);
        window->resize(800, 600);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window.get()));
        publishRequest(ctx, paths);
        QTRY_COMPARE(slideshowWindows(*window).size(), 1);

        window.reset();               // 窗口先于 ctx 销毁(与 main 同序)
        publishRequest(ctx, paths);   // 订阅 lambda 里 QPointer 判空兜底
        QTest::qWait(50);             // 跑一轮事件循环:不崩即通过
    }
};

QTEST_MAIN(SlideshowRequestE2ETest)
#include "SlideshowRequestE2ETest.moc"
