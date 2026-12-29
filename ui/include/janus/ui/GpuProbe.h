#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QString>

namespace janus::ui::GpuProbe {

// GPU 加速能力探测(片8 复核修正):能创建硬件 OpenGL 上下文并 makeCurrent
// 即视为支持;rendererName 为 GL_RENDERER(失败为空)。经 QtGui 的
// getProcAddress 直取,不引 QtOpenGL。首次调用探测一次(几 ms)后缓存,
// 后续零开销。消费方:MainWindow 启动门禁(不支持回退光栅视口防黑画布)、
// 设置页开关可用性与描述、tGpuCanvas 分支断言。
JANUS_UI_API const QString& rendererName();
JANUS_UI_API bool supported();
// 渲染器被识别为软件光栅器(llvmpipe/GDI Generic 等):供 UI 把「软件
// 渲染器」与「硬件在场但 GL 能力不足」区分表述。
JANUS_UI_API bool softwareRenderer();

// Startup admission for the D3D11 canvas. Creates and destroys a real QRhi,
// following Qt's default-adapter -> WARP fallback and software preference.
// Cached once per process; call on the GUI thread before creating an RHI child.
// This checks device creation, not hardware acceleration or future device loss.
// False on non-Windows platforms and non-native/offscreen Qt platforms.
JANUS_UI_API bool d3d11Supported();

enum class RhiBackend {
    Null,
    OpenGL,
    Metal,
    Vulkan,
    Direct3D11,
    Direct3D12,
};

JANUS_UI_API bool isSoftwareRendererName(const QString& renderer);
JANUS_UI_API bool rhiBackendSupported(RhiBackend backend);
JANUS_UI_API RhiBackend preferredRhiBackend();
JANUS_UI_API QString rhiBackendDisplayName(RhiBackend backend);
JANUS_UI_API QString rhiAdapterName();
JANUS_UI_API bool isUnifiedMemoryArchitecture();
JANUS_UI_API bool usesDirect3D11Platform();
JANUS_UI_API bool isSoftwareBackendOverride();

}  // namespace janus::ui::GpuProbe
