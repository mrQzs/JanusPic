#include <QCoreApplication>
#include "ResizeOperation.h"

#include "ResizeDialog.h"

#include <cmath>

namespace resize_engine {

QVariantMap ResizeOperation::toParams(QSize target, Algorithm algorithm, int dpi, QSize inputSize) {
    return {{QStringLiteral("w"), target.width()},
            {QStringLiteral("h"), target.height()},
            {QStringLiteral("algorithm"), int(algorithm)},
            {QStringLiteral("dpi"), dpi},
            {QStringLiteral("srcW"), inputSize.width()},
            {QStringLiteral("srcH"), inputSize.height()}};
}

QSize ResizeOperation::targetFor(const QVariantMap& p, QSize inputSize) {
    const QSize target(p.value(QStringLiteral("w")).toInt(), p.value(QStringLiteral("h")).toInt());
    const QSize recorded(p.value(QStringLiteral("srcW")).toInt(), p.value(QStringLiteral("srcH")).toInt());
    if (recorded.isEmpty() || recorded == inputSize || inputSize.isEmpty()) return target;
    // 输入尺寸变了(前面的裁剪改过):按记录时的缩放比例换算,保持同样的倍率。
    return QSize(qMax(1, int(std::lround(double(target.width()) * inputSize.width() / recorded.width()))),
                 qMax(1, int(std::lround(double(target.height()) * inputSize.height() / recorded.height()))));
}

QString ResizeOperation::title() const {
    return qtTrId("调整尺寸");
}

QString ResizeOperation::summarize(const QVariantMap& params) const {
    return QStringLiteral("%1 × %2").arg(params.value(QStringLiteral("w")).toInt())
                                     .arg(params.value(QStringLiteral("h")).toInt());
}

QVariantMap ResizeOperation::upgrade(const QVariantMap& params, int fromVersion) const {
    return fromVersion == version() ? params : QVariantMap{};
}

QImage ResizeOperation::apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const {
    if (input.isNull()) return {};
    QImage out = resize(input, targetFor(params, input.size()),
                        Algorithm(params.value(QStringLiteral("algorithm"), int(Algorithm::Lanczos)).toInt()));
    const int dpi = params.value(QStringLiteral("dpi")).toInt();
    if (!out.isNull() && dpi > 0) {
        const int dpm = qRound(dpi / 0.0254);   // dpi → dots/m
        out.setDotsPerMeterX(dpm);
        out.setDotsPerMeterY(dpm);
    }
    return out;
}

void ResizeOperation::edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                           std::function<void(const QVariantMap&)> accepted) const {
    ResizeDialog dlg(input, QString(), parent);
    dlg.setInitialState(targetFor(params, input.size()),
                        Algorithm(params.value(QStringLiteral("algorithm"), int(Algorithm::Lanczos)).toInt()),
                        params.value(QStringLiteral("dpi")).toInt());
    if (dlg.exec() == QDialog::Accepted && accepted)
        accepted(toParams(dlg.targetSize(), dlg.algorithm(), dlg.dpi(), input.size()));
}

}  // namespace resize_engine
