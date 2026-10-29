#include <QCoreApplication>
#include "FilterOperation.h"

#include "FilterDialog.h"
#include "FilterPresets.h"
#include "Lut3D.h"

#include <memory>

namespace filters {

QImage applyCubeText(const QImage& src, const QString& cubeText, double strength) {
    if (cubeText.isEmpty() || src.isNull()) return src;
    Lut3D lut;
    if (!lut.loadFromCubeText(cubeText)) return src;
    return lut.apply(src, strength);
}

QVariantMap FilterOperation::toParams(const QString& presetName, int strengthPercent, int grain, int vignette) {
    return {{QStringLiteral("preset"), presetName.isEmpty() ? QString() : presetStorageKey(presetName)},
            {QStringLiteral("strength"), strengthPercent},
            {QStringLiteral("grain"), grain},
            {QStringLiteral("vignette"), vignette}};
}

QString FilterOperation::title() const {
    return qtTrId("滤镜");
}

QString FilterOperation::summarize(const QVariantMap& params) const {
    QStringList parts;
    const QString preset = params.value(QStringLiteral("preset")).toString();
    if (!preset.isEmpty())
        parts << QStringLiteral("%1 %2%").arg(presetNameFromStorage(preset))
                                         .arg(params.value(QStringLiteral("strength")).toInt());
    if (const int grain = params.value(QStringLiteral("grain")).toInt(); grain > 0)
        parts << qtTrId("颗粒 %1").arg(grain);
    if (const int vignette = params.value(QStringLiteral("vignette")).toInt(); vignette > 0)
        parts << qtTrId("暗角 %1").arg(vignette);
    return parts.join(QStringLiteral(" · "));
}

QVariantMap FilterOperation::upgrade(const QVariantMap& params, int fromVersion) const {
    return fromVersion == version() ? params : QVariantMap{};
}

QImage FilterOperation::apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const {
    if (input.isNull()) return {};
    const QString preset = params.value(QStringLiteral("preset")).toString();
    QImage out = preset.isEmpty()
        ? input
        : applyCubeText(input, buildPresetCube(presetNameFromStorage(preset)),
                        params.value(QStringLiteral("strength"), 100).toInt() / 100.0);
    const int grain = params.value(QStringLiteral("grain")).toInt();
    const int vignette = params.value(QStringLiteral("vignette")).toInt();
    if (grain > 0 || vignette > 0) out = applyGrainVignette(out, grain, vignette);
    return out;
}

void FilterOperation::edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                           std::function<void(const QVariantMap&)> accepted) const {
    if (!m_factory) return;
    std::unique_ptr<FilterDialog> dlg(m_factory(input, parent));
    if (!dlg) return;
    const QString preset = params.value(QStringLiteral("preset")).toString();
    dlg->setInitialState(preset.isEmpty() ? QString() : presetNameFromStorage(preset),
                         params.value(QStringLiteral("strength"), 100).toInt(),
                         params.value(QStringLiteral("grain")).toInt(),
                         params.value(QStringLiteral("vignette")).toInt());
    if (dlg->exec() != QDialog::Accepted || !accepted) return;
    // 「调整…」里换成了导入的 .cube:没法记成参数,不改这一步。
    if (!dlg->selectedCube().isEmpty() && dlg->selectedPreset().isEmpty()) return;
    accepted(toParams(dlg->selectedPreset(), qRound(dlg->strength() * 100), dlg->grain(), dlg->vignette()));
}

}  // namespace filters
