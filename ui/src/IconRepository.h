#pragma once

#include <QIcon>
#include <QPixmap>
#include <QString>

class QColor;

namespace janus::ui {

// 矢量图标库:内嵌设计稿 icons.js 的 24×24 描边图标(currentColor),
// 用 QSvgRenderer 按给定颜色渲染成主题化 QIcon/QPixmap(2× 超采样保证 HiDPI 清晰)。
// 颜色随主题由调用方传入并在主题变化时重渲。
namespace IconRepository {

bool    has(const QString& id);
QPixmap pixmap(const QString& id, const QColor& color, int logicalPx);
QIcon   icon(const QString& id, const QColor& color, int logicalPx);

}  // namespace IconRepository

}  // namespace janus::ui
