#include "janus/ui/GpuProbe.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>

namespace janus::ui::GpuProbe {

namespace {
// 复核修正(中):软件光栅器也会给出非空 GL_RENDERER(QT_OPENGL=software/
// llvmpipe/RDP 的 GDI Generic/SwiftShader 等),它们不满足「GPU 加速」
// 且常比光栅视口更慢——按已知软件渲染器特征串拒绝。
bool isSoftwareRenderer(const QString& renderer) {
    static const char* kSoftwareMarks[] = {
        "llvmpipe", "software", "softpipe", "swiftshader",
        "gdi generic", "basic render",   // 微软基本显示驱动
    };
    const QString low = renderer.toLower();
    for (const char* mark : kSoftwareMarks)
        if (low.contains(QLatin1String(mark))) return true;
    return false;
}
}  // namespace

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
    return !name.isEmpty() && isSoftwareRenderer(name);
}

bool supported() {
    // 支持 = 有硬件渲染器且可用 GL ≥ 2(能跑 QOpenGLWidget 的最低线)。
    static const bool cached = []() -> bool {
        const QString& name = rendererName();
        if (name.isEmpty() || isSoftwareRenderer(name)) return false;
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

}  // namespace janus::ui::GpuProbe
