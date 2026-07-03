#pragma once

#include "janus/ui/janus_ui_export.h"

#include <QIcon>
#include <QPixmap>
#include <QString>

class QColor;

namespace janus::ui {

// 矢量图标库:内嵌设计稿 icons.js 的 24×24 描边图标(currentColor),
// 用 QSvgRenderer 按给定颜色渲染成主题化 QIcon/QPixmap(2× 超采样保证 HiDPI 清晰)。
// 颜色随主题由调用方传入并在主题变化时重渲。
// C4b:公开导出——插件(已链 janus-ui,如 annotation)可直接取用,
// 替换 Unicode 字形占位。
namespace IconRepository {

JANUS_UI_API bool    has(const QString& id);
JANUS_UI_API QPixmap pixmap(const QString& id, const QColor& color, int logicalPx);
JANUS_UI_API QIcon   icon(const QString& id, const QColor& color, int logicalPx);

}  // namespace IconRepository

}  // namespace janus::ui
