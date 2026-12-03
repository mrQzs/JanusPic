#pragma once

#include "janus/uikit/janus_uikit_export.h"
#include "janus/plugin/ThemeTypes.h"

#include <QPalette>
#include <QString>

namespace janus::uikit {

// Generate the baseline app-chrome QSS for the given mode + active accent.
// 双参版保留既有导出符号(旧编译插件按此 mangled 名解析,勿改签名),
// 等价 fontScalePercent=100。
JANUS_UI_KIT_API QString generateStyleSheet(janus::plugin::ThemeMode mode,
                                          janus::plugin::ThemeAccent accent);

// fontScalePercent 按百分比缩放 13px 基准字号(P25 字号缩放):应用级 QSS 的
// QWidget{font-size} 压过 QApplication::setFont,缩放必须落进样式表本身。
// ≤0 回落 100;越界宽夹取 50–300(策略窄域 85–130 由设置层负责)。
// 注意:不给默认值——否则与双参重载对二实参调用产生二义。
JANUS_UI_KIT_API QString generateStyleSheet(janus::plugin::ThemeMode mode,
                                          janus::plugin::ThemeAccent accent,
                                          int fontScalePercent);

// Build a QPalette aligned with the token table for the given mode + accent.
JANUS_UI_KIT_API QPalette buildPalette(janus::plugin::ThemeMode mode,
                                     janus::plugin::ThemeAccent accent);

}  // namespace janus::uikit
