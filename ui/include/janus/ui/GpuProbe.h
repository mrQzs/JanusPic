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

}  // namespace janus::ui::GpuProbe
