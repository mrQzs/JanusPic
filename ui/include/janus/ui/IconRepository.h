#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QIcon>
#include <QPixmap>
#include <QString>

class QColor;

namespace janus::ui {

// 矢量图标库:内嵌设计稿 icons.js 的 24×24 描边图标(currentColor),
// 用 QSvgRenderer 按给定颜色渲染成主题化 QIcon/QPixmap。颜色随主题由调用方
// 传入并在主题变化时重渲。
// HiDPI(F16/P58):超采样/烙入 DPR 因子随目标 DPR 自适应 ss=clamp(ceil(dpr),2,4)
// ——固定 2× 在 >200% 屏(250%/300%)会被合成器上采样发虚,自适应后精确锐利。
//   · 3 参版:自动取 QGuiApplication 在场最高屏 DPR(旧调用点透明享受)。
//   · 4 参版:显式 targetDpr(测试缝 / opt-in 精确渲染);≤0 等价 3 参自动。
//   保留 3 参导出符号不变(ABI 兼容),4 参为新增重载。
// C4b:公开导出——插件(已链 janus-ui,如 annotation)可直接取用,
// 替换 Unicode 字形占位。
namespace IconRepository {

JANUS_UI_API bool    has(const QString& id);
JANUS_UI_API QPixmap pixmap(const QString& id, const QColor& color, int logicalPx);
JANUS_UI_API QIcon   icon(const QString& id, const QColor& color, int logicalPx);
JANUS_UI_API QPixmap pixmap(const QString& id, const QColor& color, int logicalPx,
                            qreal targetDpr);
JANUS_UI_API QIcon   icon(const QString& id, const QColor& color, int logicalPx,
                          qreal targetDpr);

}  // namespace IconRepository

}  // namespace janus::ui
