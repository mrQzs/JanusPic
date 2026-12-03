// 片8 GPU 加速渲染:perf/gpuCanvas=true 时 MainWindow 给画布注入
// QOpenGLWidget 视口(QGraphicsView 合成走显卡);默认关走软件视口。
// 只构造不 show:视口子部件在 ImageView 构造期挂接,类型断言无须 GL 初始化
// (offscreen 平台可跑)。

#include "janus/ui/GpuProbe.h"
#include "janus/ui/MainWindow.h"
#include "ImageView.h"
#include "RhiResidencyWidget.h"

#include "janus/base/ConfigStore.h"
#include "janus/base/Logger.h"
#include "janus/core/CoreContext.h"

#include <QtTest>
#include <QGraphicsView>
#include <QHash>
#include <QOpenGLWidget>

using namespace janus;

namespace {
// 内存版 IConfigStore:gpuCanvas 键每例干净,不落真实 ini。
class FakeConfig final : public base::IConfigStore {
public:
    QVariant get(const QString& k, const QVariant& d = {}) const override {
        return m.value(k, d);
    }
    void set(const QString& k, const QVariant& v) override { m.insert(k, v); }
    void remove(const QString& k) override { m.remove(k); }
    void sync() override {}
    QHash<QString, QVariant> m;
};

QWidget* canvasViewport(ui::MainWindow& w) {
    auto* view = qobject_cast<QGraphicsView*>(w.centralWidget());
    return view ? view->viewport() : nullptr;
}
}  // namespace

class GpuCanvasTest : public QObject {
    Q_OBJECT
private slots:
    void softwareViewportByDefault() {
        FakeConfig cfg;
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow w(&ctx);
        QWidget* vp = canvasViewport(w);
        QVERIFY(vp);
        QVERIFY(!qobject_cast<QOpenGLWidget*>(vp));
    }

    void acceleratedCanvasWhenConfigEnabledAndSupported() {
        // 复核修正(P1):探测门禁——GL 建不起来时回退光栅防黑画布;
        // 探测结果环境相关,按 GpuProbe 分支断言(两枝均为正确行为)。
        FakeConfig cfg;
        cfg.set(QStringLiteral("perf/gpuCanvas"), true);
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow w(&ctx);
        QWidget* vp = canvasViewport(w);
        QVERIFY(vp);
#ifdef Q_OS_WIN
        QVERIFY(!qobject_cast<QOpenGLWidget*>(vp));
        auto* view = qobject_cast<ui::ImageView*>(w.centralWidget());
        QVERIFY(view);
        QCOMPARE(view->rhiCanvasEnabled(), ui::ImageView::rhiCanvasSupported());
        auto* renderer = view->findChild<ui::RhiResidencyWidget*>(QStringLiteral("imageRhiCanvas"));
        QCOMPARE(renderer != nullptr, ui::ImageView::rhiCanvasSupported());
        if (renderer) {
            QCOMPARE(renderer->backend(), ui::RhiResidencyWidget::Backend::Direct3D11);
            QVERIFY(renderer->testAttribute(Qt::WA_TransparentForMouseEvents));
        }
#else
        const bool supported = ui::GpuProbe::supported();
        QCOMPARE(qobject_cast<QOpenGLWidget*>(vp) != nullptr, supported);
        if (supported) {
            // 复核修正(P1):QOpenGLWidget 不保留局部更新,须全量重绘。
            auto* view = qobject_cast<QGraphicsView*>(w.centralWidget());
            QCOMPARE(view->viewportUpdateMode(),
                     QGraphicsView::FullViewportUpdate);
        }
#endif
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(GpuCanvas, GpuCanvasTest)
#include "GpuCanvasTest.moc"
