#pragma once

#include "janus/core/ThemeTokens.h"

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPalette>
#include <QRect>
#include <QString>
#include <QWidget>

namespace janus::ui {

// 插件状态胶囊:插件中心(B11-01)与信息与管理 ▸ 插件管理(S17)同一画法,状态词与色调
// 由 PluginHubModel 的 hubStatusText / hubStatusTone 给。on 绿 / fail 红 / restart 黄 /
// off 灰(凹底 + 发丝描边)。
inline janus::plugin::ThemeMode hubPillModeOf(const QWidget* w) {
    return w->palette().color(QPalette::Window).lightness() < 128 ? janus::plugin::ThemeMode::Dark
                                                                  : janus::plugin::ThemeMode::Light;
}

inline QColor hubToneColor(const QWidget* w, const QString& tone) {
    using janus::plugin::ThemeToken;
    const auto mode = hubPillModeOf(w);
    if (tone == QLatin1String("on")) return janus::core::tokenColor(ThemeToken::Success, mode);
    if (tone == QLatin1String("fail")) return janus::core::tokenColor(ThemeToken::Danger, mode);
    if (tone == QLatin1String("restart") || tone == QLatin1String("missing"))
        return janus::core::tokenColor(ThemeToken::Warning, mode);
    return janus::core::tokenColor(ThemeToken::TextMuted, mode);
}

// 胶囊画在 cell 左侧、垂直居中;返回胶囊宽度。
inline int paintHubStatusPill(QPainter* p, const QWidget* w, const QRect& cell, const QString& text,
                              const QString& tone) {
    using janus::plugin::ThemeToken;
    const auto mode = hubPillModeOf(w);
    const QColor c = hubToneColor(w, tone);
    const QFontMetrics fm(p->font());
    const int h = fm.height() + 6;
    const int width = fm.horizontalAdvance(text) + 26;
    const QRectF pill(cell.left() + 2, cell.center().y() - h / 2.0, width, h);
    // 色调的浅底:同色低透明度叠在表面色上(令牌表没有 success/warning/danger 的 soft 档)。
    QColor soft = c;
    soft.setAlpha(mode == janus::plugin::ThemeMode::Dark ? 46 : 30);
    const bool off = tone == QLatin1String("off");
    const bool missing = tone == QLatin1String("missing");   // 设计:「未找到」只描边、不铺底
    p->setPen(off ? QPen(janus::core::tokenColor(ThemeToken::Hairline, mode), 1)
              : missing ? QPen(c, 1) : QPen(Qt::NoPen));
    p->setBrush(off ? janus::core::tokenColor(ThemeToken::SurfaceSunken, mode)
                : missing ? QBrush(Qt::NoBrush) : QBrush(soft));
    p->drawRoundedRect(pill.adjusted(0.5, 0.5, -0.5, -0.5), h / 2.0, h / 2.0);
    p->setPen(Qt::NoPen);
    p->setBrush(c);
    p->drawEllipse(QPointF(pill.left() + 11, pill.center().y()), 3, 3);
    QFont f = p->font();
    f.setBold(true);
    p->setFont(f);
    p->setPen(c);
    p->drawText(pill.adjusted(18, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
    return width;
}

}  // namespace janus::ui
