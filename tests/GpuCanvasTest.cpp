// 片8 GPU 加速渲染:perf/gpuCanvas=true 时 MainWindow 给画布注入
// QOpenGLWidget 视口(QGraphicsView 合成走显卡);默认关走软件视口。
// 只构造不 show:视口子部件在 ImageView 构造期挂接,类型断言无须 GL 初始化
// (offscreen 平台可跑)。

#include "janus/ui/MainWindow.h"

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

    void glViewportWhenConfigEnabled() {
        FakeConfig cfg;
        cfg.set(QStringLiteral("perf/gpuCanvas"), true);
        core::CoreContext ctx(&base::Logger::instance(), &cfg);
        ctx.registerBuiltinImageSources();
        ui::MainWindow w(&ctx);
        QWidget* vp = canvasViewport(w);
        QVERIFY(vp);
        QVERIFY(qobject_cast<QOpenGLWidget*>(vp));
    }
};

QTEST_MAIN(GpuCanvasTest)
#include "GpuCanvasTest.moc"
