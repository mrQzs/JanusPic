#include <QCoreApplication>
#include "WatermarkOperation.h"

#include "WatermarkDialog.h"

namespace watermark {

QVariantMap WatermarkOperation::toParams(const TextStyle& s, const Placement& p) {
    return {{QStringLiteral("text"), s.text},
            {QStringLiteral("font"), s.font.toString()},
            {QStringLiteral("color"), s.color.name(QColor::HexArgb)},
            {QStringLiteral("stroke"), s.strokeWidth},
            {QStringLiteral("shadow"), s.shadow},
            {QStringLiteral("backplate"), s.backplate},
            {QStringLiteral("anchor"), int(p.anchor)},
            {QStringLiteral("dx"), p.offset.x()}, {QStringLiteral("dy"), p.offset.y()},
            {QStringLiteral("opacity"), p.opacity},
            {QStringLiteral("tile"), p.tile}, {QStringLiteral("tileGap"), p.tileGap},
            {QStringLiteral("rotation"), p.rotationDeg},
            {QStringLiteral("margin"), p.margin}};
}

TextStyle WatermarkOperation::styleOf(const QVariantMap& params) {
    TextStyle s;
    s.text = params.value(QStringLiteral("text")).toString();
    s.font.fromString(params.value(QStringLiteral("font")).toString());
    s.color = QColor(params.value(QStringLiteral("color"), QStringLiteral("#ffffffff")).toString());
    s.strokeWidth = params.value(QStringLiteral("stroke")).toInt();
    s.shadow = params.value(QStringLiteral("shadow")).toBool();
    s.backplate = params.value(QStringLiteral("backplate")).toBool();
    return s;
}

Placement WatermarkOperation::placementOf(const QVariantMap& params) {
    Placement p;
    p.anchor = Anchor(qBound(0, params.value(QStringLiteral("anchor"), int(Anchor::BottomRight)).toInt(), 8));
    p.offset = QPoint(params.value(QStringLiteral("dx")).toInt(), params.value(QStringLiteral("dy")).toInt());
    p.opacity = params.value(QStringLiteral("opacity"), 1.0).toDouble();
    p.tile = params.value(QStringLiteral("tile")).toBool();
    p.tileGap = params.value(QStringLiteral("tileGap")).toInt();
    p.rotationDeg = params.value(QStringLiteral("rotation")).toInt();
    p.margin = params.value(QStringLiteral("margin")).toInt();
    return p;
}

QString WatermarkOperation::title() const {
    return qtTrId("添加水印");
}

QString WatermarkOperation::summarize(const QVariantMap& params) const {
    return params.value(QStringLiteral("text")).toString();
}

QVariantMap WatermarkOperation::upgrade(const QVariantMap& params, int fromVersion) const {
    return fromVersion == version() ? params : QVariantMap{};
}

QImage WatermarkOperation::apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const {
    if (input.isNull()) return {};
    return applyTextWatermark(input, styleOf(params), placementOf(params));
}

void WatermarkOperation::edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                              std::function<void(const QVariantMap&)> accepted) const {
    WatermarkDialog dlg(input, parent);
    dlg.setInitialState(styleOf(params), placementOf(params));
    if (dlg.exec() != QDialog::Accepted || !accepted) return;
    if (!dlg.logoImage().isNull()) return;   // 「调整…」里换成了 Logo:没法记成参数,不改这一步
    accepted(toParams(dlg.textStyle(), dlg.placement()));
}

}  // namespace watermark
