// T10.2:OpenCV /DELAYLOAD 契约——加载+创建插件不得拖入 OpenCV 模块,
// 且延迟解析目标 DLL 必须可达(设计 T10 §2.3/§5,三审过门)。
//
// 复刻 PluginManager 生产加载面(PluginManager.cpp:256-293 同构):
// PreventUnloadHint|ResolveAllSymbolsHint + resolve 三入口 + abi() +
// create()/destroy()。initialize 需要完整 PluginContext,不在本测覆盖面
// (边界记录:设计门一审中1)。
//
// 模块名断言用 CMake 注入的精确 basename(GetModuleHandleW 不支持通配,
// 设计门二审高1),与 /DELAYLOAD、janus_copy_opencv_runtime 清单三处同源
// 自 JANUS_OPENCV_*_DLL,防清单漂移(设计门一审中2)。

#include <QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QLibrary>
#include <QString>

#include <windows.h>

#include "janus/plugin/IPlugin.h"

namespace {

QString dllNameCore()    { return QStringLiteral(JANUS_TEST_OPENCV_CORE_DLL); }
QString dllNameImgproc() { return QStringLiteral(JANUS_TEST_OPENCV_IMGPROC_DLL); }

bool moduleLoaded(const QString& dllName) {
    return GetModuleHandleW(reinterpret_cast<LPCWSTR>(dllName.utf16())) != nullptr;
}

QString pluginPath(const QString& id) {
    return QCoreApplication::applicationDirPath()
        + QStringLiteral("/plugins/com.janus.") + id
        + QLatin1Char('/') + id + QStringLiteral(".dll");
}

}  // namespace

class OpenCvDelayLoadTest : public QObject {
    Q_OBJECT

private slots:
    // ① 4 个 OpenCV 消费插件逐个按生产序加载+创建+销毁,全程 OpenCV
    //    模块不得进入进程(Release 断 delay-load 生效;Debug 插件本无
    //    OpenCV import,平凡成立,锁「Debug 插件加载自足」)。
    void pluginLoadDoesNotPullOpenCv_data() {
        QTest::addColumn<QString>("id");
        QTest::newRow("resize")       << QStringLiteral("resize");
        QTest::newRow("palette")      << QStringLiteral("palette");
        QTest::newRow("auto-enhance") << QStringLiteral("auto-enhance");
        QTest::newRow("geometry")     << QStringLiteral("geometry");
    }
    void pluginLoadDoesNotPullOpenCv() {
        QFETCH(QString, id);
        QVERIFY2(!moduleLoaded(dllNameCore()) && !moduleLoaded(dllNameImgproc()),
                 "前置:测试进程不得已含 OpenCV 模块");

        const QString path = pluginPath(id);
        QVERIFY2(QFile::exists(path), qPrintable(path));

        QLibrary lib(path);
        lib.setLoadHints(QLibrary::PreventUnloadHint | QLibrary::ResolveAllSymbolsHint);
        QVERIFY2(lib.load(), qPrintable(lib.errorString()));

        auto abi = reinterpret_cast<const char* (*)()>(lib.resolve("janus_plugin_abi"));
        auto create = reinterpret_cast<janus::plugin::IPlugin* (*)()>(
            lib.resolve("janus_plugin_create"));
        auto destroy = reinterpret_cast<void (*)(janus::plugin::IPlugin*)>(
            lib.resolve("janus_plugin_destroy"));
        QVERIFY(abi);
        QVERIFY(create);
        QVERIFY(destroy);
        QVERIFY(abi() != nullptr);

        janus::plugin::IPlugin* p = create();
        QVERIFY(p);
        destroy(p);

        QVERIFY2(!moduleLoaded(dllNameCore()),
                 "加载+创建插件不得拖入 opencv core(delay-load 契约)");
        QVERIFY2(!moduleLoaded(dllNameImgproc()),
                 "加载+创建插件不得拖入 opencv imgproc(delay-load 契约)");
    }

    // ② 延迟解析可达性:core 与 imgproc 逐一显式加载成功(输出目录即
    //    DLL 唯一运行来源;防「删 imgproc 留 core」半分发态——设计门
    //    一审中2)。Debug 不拷 OpenCV 运行时,QSKIP。
    void opencvRuntimeReachable() {
#ifndef NDEBUG
        QSKIP("Debug 配置不链不拷 OpenCV(janus::opencv 门控)");
#else
        for (const QString& name : {dllNameCore(), dllNameImgproc()}) {
            HMODULE h = LoadLibraryW(reinterpret_cast<LPCWSTR>(name.utf16()));
            QVERIFY2(h != nullptr,
                     qPrintable(QStringLiteral("%1 必须可从输出目录解析(延迟"
                                               "触发时的搜索序)").arg(name)));
            FreeLibrary(h);
        }
#endif
    }
};

QTEST_GUILESS_MAIN(OpenCvDelayLoadTest)
#include "OpenCvDelayLoadTest.moc"
