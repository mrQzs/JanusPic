#include "janus/ui/GpuProbe.h"
#include "UmaImageAllocator.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOperatingSystemVersion>
#include <QThread>
#ifdef JANUS_ENABLE_QRHI_WIDGET
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
#include <QVulkanFunctions>
#include <QVulkanInstance>
#endif
#include <memory>
#endif

namespace janus::ui::GpuProbe {

namespace {

bool preferSoftwareRhi() {
    return qEnvironmentVariableIntValue("QSG_RHI_PREFER_SOFTWARE_RENDERER") != 0;
}

#ifdef JANUS_ENABLE_QRHI_WIDGET
QRhi::Flags defaultRhiFlags() {
    QRhi::Flags flags;
    if (preferSoftwareRhi())
        flags |= QRhi::PreferSoftwareRenderer;
    if (qEnvironmentVariableIntValue("QSG_RHI_PROFILE"))
        flags |= QRhi::EnableDebugMarkers | QRhi::EnableTimestamps;
    return flags;
}

struct ProbeOutcome {
    bool supported = false;
    QString adapterName;
    bool unifiedMemory = false;
};

ProbeOutcome probeD3D11Once() {
    static const ProbeOutcome cached = []() -> ProbeOutcome {
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() != QLatin1String("windows"))
            return {};
        QRhi::Flags flags = defaultRhiFlags();
        QRhiD3D11InitParams params;
        std::unique_ptr<QRhi> device(QRhi::create(QRhi::D3D11, &params, flags));
        if (!device && !flags.testFlag(QRhi::PreferSoftwareRenderer)) {
            flags |= QRhi::PreferSoftwareRenderer;
            device.reset(QRhi::create(QRhi::D3D11, &params, flags));
        }
        if (!device)
            return {};
        const auto driver = device->driverInfo();
        const bool uma = probeRhiUnifiedMemory(device.get());
        return {true, QString::fromUtf8(driver.deviceName), uma};
#else
        return {};
#endif
    }();
    return cached;
}

ProbeOutcome probeMetalOnce() {
    static const ProbeOutcome cached = []() -> ProbeOutcome {
#if QT_CONFIG(metal)
        if (QGuiApplication::platformName() != QLatin1String("cocoa"))
            return {};
        const QRhi::Flags flags = defaultRhiFlags();
        QRhiMetalInitParams params;
        std::unique_ptr<QRhi> device(QRhi::create(QRhi::Metal, &params, flags));
        if (!device)
            return {};
        const QRhiDriverInfo driver = device->driverInfo();
        const QString name = QString::fromUtf8(driver.deviceName).trimmed();
        const bool isSoftware = driver.deviceType == QRhiDriverInfo::CpuDevice
            || (!name.isEmpty() && isSoftwareRendererName(name));
        if (isSoftware && !preferSoftwareRhi())
            return {};
#if defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
        constexpr bool kMetalUma = true;
#else
        const bool kMetalUma = (driver.deviceType == QRhiDriverInfo::IntegratedDevice);
#endif
        return {true, name, kMetalUma};
#else
        return {};
#endif
    }();
    return cached;
}

ProbeOutcome probeVulkanOnce() {
    static const ProbeOutcome cached = []() -> ProbeOutcome {
#if QT_CONFIG(vulkan) && __has_include(<vulkan/vulkan.h>)
        QVulkanInstance inst;
        inst.setExtensions(QRhiVulkanInitParams::preferredInstanceExtensions());
        if (!inst.create())
            return {};
        const QRhi::Flags flags = defaultRhiFlags();
        QRhiVulkanInitParams params;
        params.inst = &inst;
        std::unique_ptr<QRhi> device(QRhi::create(QRhi::Vulkan, &params, flags));
        if (!device)
            return {};
        const QRhiDriverInfo driver = device->driverInfo();
        const QString name = QString::fromUtf8(driver.deviceName).trimmed();
        bool cpuDevice = driver.deviceType == QRhiDriverInfo::CpuDevice
            || (!name.isEmpty() && isSoftwareRendererName(name));
        if (const auto* handles = static_cast<const QRhiVulkanNativeHandles*>(device->nativeHandles());
            handles && handles->physDev != VK_NULL_HANDLE) {
            if (QVulkanFunctions* f = inst.functions()) {
                VkPhysicalDeviceProperties props{};
                f->vkGetPhysicalDeviceProperties(handles->physDev, &props);
                if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU)
                    cpuDevice = true;
            }
        }
        if (cpuDevice && !preferSoftwareRhi())
            return {};
        return {true, name};
#else
        return {};
#endif
    }();
    return cached;
}

ProbeOutcome probeOpenGLOnce() {
    static const ProbeOutcome cached = []() -> ProbeOutcome {
#if QT_CONFIG(opengl)
        if (!supported() && !preferSoftwareRhi())
            return {};
        const QRhi::Flags flags = defaultRhiFlags();
        QRhiGles2InitParams params;
        params.fallbackSurface = QRhiGles2InitParams::newFallbackSurface();
        std::unique_ptr<QRhi> device(QRhi::create(QRhi::OpenGLES2, &params, flags));
        ProbeOutcome out;
        if (device) {
            const auto* handles = static_cast<const QRhiGles2NativeHandles*>(device->nativeHandles());
            const QOpenGLContext* glctx = handles ? handles->context : nullptr;
            bool glslSupported = false;
            if (glctx) {
                const QSurfaceFormat fmt = glctx->format();
                // residency.{vert,frag}.qsb only embed GLSL 300 es / 330; reject
                // legacy OpenGL 2.1 Compatibility contexts (e.g. macOS default).
                glslSupported = glctx->isOpenGLES()
                    ? fmt.majorVersion() >= 3
                    : (fmt.majorVersion() > 3 || (fmt.majorVersion() == 3 && fmt.minorVersion() >= 3));
            }
            const QRhiDriverInfo driver = device->driverInfo();
            const QString name = QString::fromUtf8(driver.deviceName).trimmed();
            const bool isSoftware = driver.deviceType == QRhiDriverInfo::CpuDevice
                || (!name.isEmpty() && isSoftwareRendererName(name));
            if (glslSupported && (!isSoftware || preferSoftwareRhi())) {
                out.supported = true;
                out.adapterName = !name.isEmpty() ? name : rendererName();
            }
        }
        device.reset();
        delete params.fallbackSurface;
        return out;
#else
        return {};
#endif
    }();
    return cached;
}

bool guiProbeReady() {
    auto* app = qobject_cast<QGuiApplication*>(QCoreApplication::instance());
    if (!app || QThread::currentThread() != app->thread())
        return false;
    const QString plat = QGuiApplication::platformName();
    return plat != QLatin1String("offscreen") && plat != QLatin1String("minimal");
}

ProbeOutcome probeOutcomeFor(RhiBackend backend) {
    if (!guiProbeReady())
        return {};
    switch (backend) {
    case RhiBackend::Direct3D11:
        return probeD3D11Once();
    case RhiBackend::Metal:
        return probeMetalOnce();
    case RhiBackend::Vulkan:
        return probeVulkanOnce();
    case RhiBackend::OpenGL:
        return probeOpenGLOnce();
    case RhiBackend::Direct3D12:
    case RhiBackend::Null:
        return {};
    }
    return {};
}
#endif

}  // namespace

bool isSoftwareRendererName(const QString& renderer) {
    static const char* kSoftwareMarks[] = {
        "llvmpipe", "lavapipe", "software", "softpipe", "swiftshader",
        "gdi generic", "basic render",   // Microsoft Basic Render Driver
    };
    const QString low = renderer.toLower();
    for (const char* mark : kSoftwareMarks)
        if (low.contains(QLatin1String(mark))) return true;
    return false;
}

const QString& rendererName() {
    static const QString cached = []() -> QString {
        QOffscreenSurface surface;
        surface.create();
        if (!surface.isValid()) return {};
        QOpenGLContext glctx;
        if (!glctx.create() || !glctx.makeCurrent(&surface)) return {};
        typedef const unsigned char* (QOPENGLF_APIENTRYP GlGetStringFn)(unsigned int);
        auto fn = reinterpret_cast<GlGetStringFn>(glctx.getProcAddress("glGetString"));
        QString name;
        constexpr unsigned int kGlRenderer = 0x1F01;   // GL_RENDERER
        if (fn)
            if (const unsigned char* s = fn(kGlRenderer))
                name = QString::fromLatin1(reinterpret_cast<const char*>(s)).trimmed();
        glctx.doneCurrent();
        return name;
    }();
    return cached;
}

bool softwareRenderer() {
    const QString& name = rendererName();
    return !name.isEmpty() && isSoftwareRendererName(name);
}

bool supported() {
    // Supported = hardware OpenGL renderer with GL major version >= 2.
    static const bool cached = []() -> bool {
        const QString& name = rendererName();
        if (name.isEmpty() || isSoftwareRendererName(name)) return false;
        QOffscreenSurface surface;
        surface.create();
        if (!surface.isValid()) return false;
        QOpenGLContext glctx;
        if (!glctx.create() || !glctx.makeCurrent(&surface)) return false;
        const bool ok = glctx.format().majorVersion() >= 2;
        glctx.doneCurrent();
        return ok;
    }();
    return cached;
}

bool d3d11Supported() {
    return rhiBackendSupported(RhiBackend::Direct3D11);
}

bool isSoftwareBackendOverride() {
    const QString overrideName = qEnvironmentVariable("JANUS_RHI_BACKEND").trimmed().toLower();
    return overrideName == QLatin1String("software")
        || overrideName == QLatin1String("null")
        || overrideName == QLatin1String("cpu");
}

bool rhiBackendSupported(RhiBackend backend) {
    if (backend == RhiBackend::Null)
        return true;
#ifdef JANUS_ENABLE_QRHI_WIDGET
    return probeOutcomeFor(backend).supported;
#else
    return false;
#endif
}

RhiBackend preferredRhiBackend() {
#ifndef JANUS_ENABLE_QRHI_WIDGET
    return RhiBackend::Null;
#else
    if (isSoftwareBackendOverride())
        return RhiBackend::Null;

    const QString overrideName = qEnvironmentVariable("JANUS_RHI_BACKEND").trimmed().toLower();
    if (!overrideName.isEmpty()) {
        if (overrideName == QLatin1String("d3d11") || overrideName == QLatin1String("direct3d11"))
            return rhiBackendSupported(RhiBackend::Direct3D11) ? RhiBackend::Direct3D11 : RhiBackend::Null;
        if (overrideName == QLatin1String("metal"))
            return rhiBackendSupported(RhiBackend::Metal) ? RhiBackend::Metal : RhiBackend::Null;
        if (overrideName == QLatin1String("vulkan"))
            return rhiBackendSupported(RhiBackend::Vulkan) ? RhiBackend::Vulkan : RhiBackend::Null;
        if (overrideName == QLatin1String("opengl") || overrideName == QLatin1String("gl"))
            return rhiBackendSupported(RhiBackend::OpenGL) ? RhiBackend::OpenGL : RhiBackend::Null;
        return RhiBackend::Null;
    }

    const auto os = QOperatingSystemVersion::currentType();
    if (os == QOperatingSystemVersion::Windows)
        return rhiBackendSupported(RhiBackend::Direct3D11) ? RhiBackend::Direct3D11 : RhiBackend::Null;
    if (os == QOperatingSystemVersion::MacOS) {
        if (rhiBackendSupported(RhiBackend::Metal))
            return RhiBackend::Metal;
        if (rhiBackendSupported(RhiBackend::OpenGL))
            return RhiBackend::OpenGL;
        return RhiBackend::Null;
    }
    if (rhiBackendSupported(RhiBackend::Vulkan))
        return RhiBackend::Vulkan;
    if (rhiBackendSupported(RhiBackend::OpenGL))
        return RhiBackend::OpenGL;
    return RhiBackend::Null;
#endif
}

QString rhiBackendDisplayName(RhiBackend backend) {
    switch (backend) {
    case RhiBackend::Direct3D11: return QStringLiteral("Direct3D 11");
    case RhiBackend::Direct3D12: return QStringLiteral("Direct3D 12");
    case RhiBackend::Metal: return QStringLiteral("Metal");
    case RhiBackend::Vulkan: return QStringLiteral("Vulkan");
    case RhiBackend::OpenGL: return QStringLiteral("OpenGL");
    case RhiBackend::Null: return QStringLiteral("Null");
    }
    return QStringLiteral("Null");
}

QString rhiAdapterName() {
#ifdef JANUS_ENABLE_QRHI_WIDGET
    const RhiBackend backend = preferredRhiBackend();
    if (backend == RhiBackend::Null)
        return {};
    return probeOutcomeFor(backend).adapterName;
#else
    return {};
#endif
}

bool isUnifiedMemoryArchitecture() {
#ifdef JANUS_ENABLE_QRHI_WIDGET
    const RhiBackend backend = preferredRhiBackend();
    if (backend == RhiBackend::Null)
        return false;
    return probeOutcomeFor(backend).unifiedMemory;
#else
    return false;
#endif
}

bool usesDirect3D11Platform() {
    return QOperatingSystemVersion::currentType() == QOperatingSystemVersion::Windows;
}

}  // namespace janus::ui::GpuProbe
