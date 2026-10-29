#pragma once

#include "janus/plugin/ThemeTypes.h"

#include <QColor>
#include <QString>

#include <functional>

class QLabel;
class QWidget;

// AI 模型页和推理设备页共用的小件:主题取色、状态芯片、Windows ML 许可确认、显卡错误摘要。
namespace ai_models {

using ThemeColor = std::function<QColor(janus::plugin::ThemeToken)>;

// 有 IThemeService 就用主题色,没有(测试)按调色板近似。
QColor tokenColor(const ThemeColor& theme, const QWidget* host, janus::plugin::ThemeToken token);
int designPx(const QWidget* host, qreal design);   // 设计稿字号按当前字体等比缩放
void styleChip(QLabel* chip, const QString& text, janus::plugin::ThemeToken tone,
               const ThemeColor& theme, const QWidget* host);

// 下载显卡加速包前给用户看微软的许可条款;同意返回 true。
bool acceptGpuRuntimeLicense(QWidget* parent);

// 「设备已移除 · 887A0005」:从 worker 带回的原文里认出 HRESULT,常见的给中文名。
QString gpuErrorSummary(const QString& detail);

}  // namespace ai_models
