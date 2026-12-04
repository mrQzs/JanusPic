#include "janus/ui/GpuProbe.h"

#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QScopeGuard>
#include <QSurfaceFormat>
#include <QtTest>

using namespace janus::ui;

class GpuProbeTest final : public QObject {
    Q_OBJECT
private slots:
    void softwareRendererFilterMatchesKnownNames() {
        QVERIFY(GpuProbe::isSoftwareRendererName(QStringLiteral("llvmpipe (LLVM 17.0.6, 256 bits)")));
        QVERIFY(GpuProbe::isSoftwareRendererName(QStringLiteral("lavapipe")));
        QVERIFY(GpuProbe::isSoftwareRendererName(QStringLiteral("Google SwiftShader")));
        QVERIFY(GpuProbe::isSoftwareRendererName(QStringLiteral("softpipe")));
        QVERIFY(GpuProbe::isSoftwareRendererName(QStringLiteral("GDI Generic")));
        QVERIFY(GpuProbe::isSoftwareRendererName(QStringLiteral("Microsoft Basic Render Driver")));
        QVERIFY(GpuProbe::isSoftwareRendererName(QStringLiteral("Software Renderer")));

        QVERIFY(!GpuProbe::isSoftwareRendererName(QString()));
        QVERIFY(!GpuProbe::isSoftwareRendererName(QStringLiteral("Apple M3 Pro")));
        QVERIFY(!GpuProbe::isSoftwareRendererName(QStringLiteral("NVIDIA GeForce RTX 4090")));
        QVERIFY(!GpuProbe::isSoftwareRendererName(QStringLiteral("AMD Radeon RX 7900 XT")));
    }

    void offscreenPlatformUsesNullRhiBackend() {
        const QString platform = QGuiApplication::platformName();
        if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal")) {
            QCOMPARE(GpuProbe::preferredRhiBackend(), GpuProbe::RhiBackend::Null);
            QVERIFY(GpuProbe::rhiAdapterName().isEmpty());
            QVERIFY(!GpuProbe::rhiBackendSupported(GpuProbe::RhiBackend::Direct3D11));
            QVERIFY(!GpuProbe::rhiBackendSupported(GpuProbe::RhiBackend::Metal));
            QVERIFY(!GpuProbe::rhiBackendSupported(GpuProbe::RhiBackend::Vulkan));
            QVERIFY(!GpuProbe::rhiBackendSupported(GpuProbe::RhiBackend::OpenGL));
        }
        QVERIFY(GpuProbe::rhiBackendSupported(GpuProbe::RhiBackend::Null));
    }

    void softwareEnvOverrideForcesNullBackend() {
        const bool hadEnv = qEnvironmentVariableIsSet("JANUS_RHI_BACKEND");
        const QByteArray oldEnv = qgetenv("JANUS_RHI_BACKEND");
        const auto restore = qScopeGuard([&] {
            if (hadEnv)
                qputenv("JANUS_RHI_BACKEND", oldEnv);
            else
                qunsetenv("JANUS_RHI_BACKEND");
        });

        for (const char* token : {"software", "null", "cpu", "SOFTWARE"}) {
            qputenv("JANUS_RHI_BACKEND", token);
            QVERIFY(GpuProbe::isSoftwareBackendOverride());
            QCOMPARE(GpuProbe::preferredRhiBackend(), GpuProbe::RhiBackend::Null);
            QVERIFY(GpuProbe::rhiAdapterName().isEmpty());
        }

        qputenv("JANUS_RHI_BACKEND", "nonexistent-rhi-backend");
        QVERIFY(!GpuProbe::isSoftwareBackendOverride());
        QCOMPARE(GpuProbe::preferredRhiBackend(), GpuProbe::RhiBackend::Null);
    }

    void backendDisplayNamesAndPlatformMatch() {
        QCOMPARE(GpuProbe::rhiBackendDisplayName(GpuProbe::RhiBackend::Direct3D11), QStringLiteral("Direct3D 11"));
        QCOMPARE(GpuProbe::rhiBackendDisplayName(GpuProbe::RhiBackend::Direct3D12), QStringLiteral("Direct3D 12"));
        QCOMPARE(GpuProbe::rhiBackendDisplayName(GpuProbe::RhiBackend::Metal), QStringLiteral("Metal"));
        QCOMPARE(GpuProbe::rhiBackendDisplayName(GpuProbe::RhiBackend::Vulkan), QStringLiteral("Vulkan"));
        QCOMPARE(GpuProbe::rhiBackendDisplayName(GpuProbe::RhiBackend::OpenGL), QStringLiteral("OpenGL"));
        QCOMPARE(GpuProbe::rhiBackendDisplayName(GpuProbe::RhiBackend::Null), QStringLiteral("Null"));
#ifdef Q_OS_WIN
        QVERIFY(GpuProbe::usesDirect3D11Platform());
#else
        QVERIFY(!GpuProbe::usesDirect3D11Platform());
#endif
    }

    void openGlOverrideRespectsShaderVersionAndNeverCrashes() {
        const bool hadEnv = qEnvironmentVariableIsSet("JANUS_RHI_BACKEND");
        const QByteArray oldEnv = qgetenv("JANUS_RHI_BACKEND");
        const auto restore = qScopeGuard([&] {
            if (hadEnv)
                qputenv("JANUS_RHI_BACKEND", oldEnv);
            else
                qunsetenv("JANUS_RHI_BACKEND");
        });

        qputenv("JANUS_RHI_BACKEND", "opengl");
        QVERIFY(!GpuProbe::isSoftwareBackendOverride());
        const bool glSupported = GpuProbe::rhiBackendSupported(GpuProbe::RhiBackend::OpenGL);
        const GpuProbe::RhiBackend preferred = GpuProbe::preferredRhiBackend();
        QCOMPARE(preferred, glSupported ? GpuProbe::RhiBackend::OpenGL : GpuProbe::RhiBackend::Null);
        if (!glSupported)
            QVERIFY(GpuProbe::rhiAdapterName().isEmpty());

        qputenv("JANUS_RHI_BACKEND", "gl");
        QCOMPARE(GpuProbe::preferredRhiBackend(), preferred);

        const QString platform = QGuiApplication::platformName();
        if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal")) {
            QVERIFY(!glSupported);
            QCOMPARE(preferred, GpuProbe::RhiBackend::Null);
        }
#if QT_CONFIG(opengl)
        else {
            QOffscreenSurface surface;
            surface.create();
            QOpenGLContext glctx;
            if (surface.isValid() && glctx.create() && glctx.makeCurrent(&surface)) {
                const QSurfaceFormat fmt = glctx.format();
                const bool meetsGlsl330 = glctx.isOpenGLES()
                    ? fmt.majorVersion() >= 3
                    : (fmt.majorVersion() > 3 || (fmt.majorVersion() == 3 && fmt.minorVersion() >= 3));
                glctx.doneCurrent();
                if (!meetsGlsl330) {
                    QVERIFY(!glSupported);
                    QCOMPARE(preferred, GpuProbe::RhiBackend::Null);
                }
            }
        }
#endif
    }
};

#include "SuiteRunner.h"
JANUS_TEST_MAIN(GpuProbe, GpuProbeTest)
#include "GpuProbeTest.moc"
