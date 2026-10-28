#include <QCoreApplication>
#include "ColorAdjustOperation.h"

#include "ColorAdjustDialog.h"

#include <QStringList>

#include <cmath>
#include <memory>

namespace color_adjust {

namespace {

QVariantList curveToList(const CurvePoints& points) {
    QVariantList out;
    for (const QPointF& pt : points) out << pt.x() << pt.y();
    return out;
}

CurvePoints curveFromList(const QVariantList& list) {
    CurvePoints out;
    for (int i = 0; i + 1 < list.size(); i += 2) out.append(QPointF(list[i].toDouble(), list[i + 1].toDouble()));
    return out;
}

QString signedText(int v) {
    if (v > 0) return QStringLiteral("+%1").arg(v);
    if (v < 0) return QStringLiteral("−%1").arg(-v);
    return QStringLiteral("0");
}

bool trivialCurve(const CurvePoints& pts) {
    return pts.isEmpty() || (pts.size() == 2 && pts.first() == QPointF(0, 0) && pts.last() == QPointF(1, 1));
}

}  // namespace

QVariantMap ColorAdjustOperation::toParams(const Params& p) {
    QVariantList hsl;
    for (const HslShift& h : p.hsl) hsl << h.hue << h.saturation << h.lightness;
    return {{QStringLiteral("brightness"), p.brightness},
            {QStringLiteral("contrast"), p.contrast},
            {QStringLiteral("gamma"), p.gamma},
            {QStringLiteral("saturation"), p.saturation},
            {QStringLiteral("temperature"), p.temperature},
            {QStringLiteral("tint"), p.tint},
            {QStringLiteral("shadows"), p.shadows},
            {QStringLiteral("highlights"), p.highlights},
            {QStringLiteral("whites"), p.whites},
            {QStringLiteral("blacks"), p.blacks},
            {QStringLiteral("clarity"), p.clarity},
            {QStringLiteral("vibrance"), p.vibrance},
            {QStringLiteral("sharpen"), p.sharpen},
            {QStringLiteral("denoise"), p.denoise},
            {QStringLiteral("curveRgb"), curveToList(p.curveRgb)},
            {QStringLiteral("curveR"), curveToList(p.curveR)},
            {QStringLiteral("curveG"), curveToList(p.curveG)},
            {QStringLiteral("curveB"), curveToList(p.curveB)},
            {QStringLiteral("hsl"), hsl}};
}

Params ColorAdjustOperation::fromParams(const QVariantMap& m) {
    Params p;
    p.brightness = m.value(QStringLiteral("brightness"), p.brightness).toInt();
    p.contrast = m.value(QStringLiteral("contrast"), p.contrast).toDouble();
    p.gamma = m.value(QStringLiteral("gamma"), p.gamma).toDouble();
    p.saturation = m.value(QStringLiteral("saturation"), p.saturation).toDouble();
    p.temperature = m.value(QStringLiteral("temperature"), p.temperature).toInt();
    p.tint = m.value(QStringLiteral("tint"), p.tint).toInt();
    p.shadows = m.value(QStringLiteral("shadows"), p.shadows).toInt();
    p.highlights = m.value(QStringLiteral("highlights"), p.highlights).toInt();
    p.whites = m.value(QStringLiteral("whites"), p.whites).toInt();
    p.blacks = m.value(QStringLiteral("blacks"), p.blacks).toInt();
    p.clarity = m.value(QStringLiteral("clarity"), p.clarity).toInt();
    p.vibrance = m.value(QStringLiteral("vibrance"), p.vibrance).toInt();
    p.sharpen = m.value(QStringLiteral("sharpen"), p.sharpen).toInt();
    p.denoise = m.value(QStringLiteral("denoise"), p.denoise).toInt();
    p.curveRgb = curveFromList(m.value(QStringLiteral("curveRgb")).toList());
    p.curveR = curveFromList(m.value(QStringLiteral("curveR")).toList());
    p.curveG = curveFromList(m.value(QStringLiteral("curveG")).toList());
    p.curveB = curveFromList(m.value(QStringLiteral("curveB")).toList());
    const QVariantList hsl = m.value(QStringLiteral("hsl")).toList();
    for (int i = 0; i < int(p.hsl.size()) && i * 3 + 2 < hsl.size(); ++i)
        p.hsl[i] = {hsl[i * 3].toInt(), hsl[i * 3 + 1].toInt(), hsl[i * 3 + 2].toInt()};
    return p;
}

QString ColorAdjustOperation::title() const {
    return qtTrId("基础调色");
}

QString ColorAdjustOperation::summarize(const QVariantMap& params) const {
    const Params p = fromParams(params);
    const struct { QString name; int delta; } items[] = {
        {qtTrId("亮度"), p.brightness},
        {qtTrId("对比度"), int(std::lround(p.contrast * 100)) - 100},
        {QStringLiteral("Gamma"), int(std::lround(p.gamma * 100)) - 100},
        {qtTrId("色温"), p.temperature},
        {qtTrId("色调"), p.tint},
        {qtTrId("高光"), p.highlights},
        {qtTrId("阴影"), p.shadows},
        {qtTrId("白色"), p.whites},
        {qtTrId("黑色"), p.blacks},
        {qtTrId("自然饱和度"), p.vibrance},
        {qtTrId("饱和度"), int(std::lround(p.saturation * 100)) - 100},
        {qtTrId("清晰度"), p.clarity},
        {qtTrId("锐化"), p.sharpen},
        {qtTrId("降噪"), p.denoise},
    };
    QStringList parts;
    for (const auto& it : items)
        if (it.delta != 0) parts << it.name + QLatin1Char(' ') + signedText(it.delta);
    if (!trivialCurve(p.curveRgb) || !trivialCurve(p.curveR) || !trivialCurve(p.curveG) || !trivialCurve(p.curveB))
        parts << qtTrId("曲线");
    for (const HslShift& h : p.hsl)
        if (!h.isZero()) {
            parts << QStringLiteral("HSL");
            break;
        }
    return parts.join(QStringLiteral(" · "));
}

QVariantMap ColorAdjustOperation::upgrade(const QVariantMap& params, int fromVersion) const {
    return fromVersion == version() ? params : QVariantMap{};
}

QImage ColorAdjustOperation::apply(const QImage& input, const QVariantMap& params,
                                   const std::atomic_bool*) const {
    return color_adjust::apply(input, fromParams(params));
}

void ColorAdjustOperation::edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                                std::function<void(const QVariantMap&)> accepted) const {
    std::unique_ptr<QDialog> owner(m_factory ? m_factory(input, parent) : nullptr);
    auto* dlg = qobject_cast<ColorAdjustDialog*>(owner.get());
    if (!dlg) return;
    dlg->setParams(fromParams(params));
    if (dlg->exec() == QDialog::Accepted && accepted) accepted(toParams(dlg->params()));
}

}  // namespace color_adjust
