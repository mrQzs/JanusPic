#include "janus/ui/GpuProbe.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>

namespace janus::ui::GpuProbe {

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

bool supported() { return !rendererName().isEmpty(); }

}  // namespace janus::ui::GpuProbe
