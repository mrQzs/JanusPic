#include <QCoreApplication>
#include "LensOperation.h"

#include "LensDialog.h"

#include <memory>

namespace lens {

Profile LensOperation::profileFor(const QVariantMap& p) {
    const double crop = p.value(QStringLiteral("crop"), 1.0).toDouble();
    const Lens* lens = Database::builtin().lens(p.value(QStringLiteral("lensMaker")).toString(),
                                                p.value(QStringLiteral("lensModel")).toString());
    if (!lens) {
        Profile none;
        none.calibCrop = crop;   // 通用暗角:r = 1 落在这张图的角上
        return none;
    }
    return interpolate(*lens, crop, p.value(QStringLiteral("focal")).toDouble(),
                       p.value(QStringLiteral("aperture")).toDouble(),
                       p.value(QStringLiteral("distance"), 1000.0).toDouble());
}

Settings LensOperation::settingsFor(const QVariantMap& p) {
    Settings s;
    s.distortion = p.value(QStringLiteral("distortion"), true).toBool();
    s.tca = p.value(QStringLiteral("tca"), true).toBool();
    s.vignetting = p.value(QStringLiteral("vignetting"), true).toBool();
    s.crop = p.value(QStringLiteral("crop"), 1.0).toDouble();
    s.manualVignette = p.value(QStringLiteral("manualVignette"), 0.0).toDouble();
    return s;
}

QString LensOperation::title() const {
    return qtTrId("镜头校正");
}

QString LensOperation::summarize(const QVariantMap& p) const {
    const QString model = p.value(QStringLiteral("lensModel")).toString();
    if (model.isEmpty())
        return qtTrId("通用暗角 %1%").arg(qRound(p.value(QStringLiteral("manualVignette")).toDouble() * 100));
    const double focal = p.value(QStringLiteral("focal")).toDouble();
    return focal > 0 ? QStringLiteral("%1 · %2 mm").arg(model).arg(focal) : model;
}

QVariantMap LensOperation::upgrade(const QVariantMap& params, int fromVersion) const {
    return fromVersion == version() ? params : QVariantMap{};
}

QImage LensOperation::apply(const QImage& input, const QVariantMap& params, const std::atomic_bool* cancel) const {
    if (input.isNull()) return {};
    return correct(input, profileFor(params), settingsFor(params), cancel);
}

void LensOperation::edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                         std::function<void(const QVariantMap&)> accepted) const {
    if (!m_factory) return;
    std::unique_ptr<LensDialog> dlg(m_factory(input, parent));
    if (!dlg) return;
    dlg->setInitialState(params);
    if (dlg->exec() == QDialog::Accepted && accepted) accepted(dlg->params());
}

}  // namespace lens
