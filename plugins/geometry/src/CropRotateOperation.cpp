#include <QCoreApplication>
#include "CropRotateOperation.h"

#include "CropRotateDialog.h"
#include "GeometryEngine.h"

#include <QStringList>

namespace geometry {

namespace {

bool isFullBox(const QRectF& box) {
    return qFuzzyIsNull(box.x()) && qFuzzyIsNull(box.y())
        && qFuzzyCompare(box.width(), 1.0) && qFuzzyCompare(box.height(), 1.0);
}

bool isPureCrop(const CropRotateModel::Snapshot& s) {
    return s.rot90 == 0 && !s.flipH && !s.flipV && qFuzzyIsNull(s.angle);
}

// 纯裁剪按归一化框直接换算像素(画布框选来的选区可能小于工作台的最小框,不经模型钳制)。
QRect pureCropRect(const QRectF& box, QSize size) {
    return QRect(qRound(box.x() * size.width()), qRound(box.y() * size.height()),
                 qRound(box.width() * size.width()), qRound(box.height() * size.height()));
}

}  // namespace

QVariantMap CropRotateOperation::toParams(const CropRotateModel::Snapshot& s, QSize inputSize) {
    return {{QStringLiteral("x"), s.box.x()},
            {QStringLiteral("y"), s.box.y()},
            {QStringLiteral("w"), s.box.width()},
            {QStringLiteral("h"), s.box.height()},
            {QStringLiteral("ratioLocked"), s.ratioLocked},
            {QStringLiteral("ratio"), s.ratio},
            {QStringLiteral("angle"), s.angle},
            {QStringLiteral("rot90"), s.rot90},
            {QStringLiteral("flipH"), s.flipH},
            {QStringLiteral("flipV"), s.flipV},
            {QStringLiteral("srcW"), inputSize.width()},
            {QStringLiteral("srcH"), inputSize.height()}};
}

CropRotateModel::Snapshot CropRotateOperation::fromParams(const QVariantMap& p) {
    CropRotateModel::Snapshot s = fullFrame();
    s.box = QRectF(p.value(QStringLiteral("x"), 0.0).toDouble(), p.value(QStringLiteral("y"), 0.0).toDouble(),
                   p.value(QStringLiteral("w"), 1.0).toDouble(), p.value(QStringLiteral("h"), 1.0).toDouble());
    s.ratioLocked = p.value(QStringLiteral("ratioLocked")).toBool();
    s.ratio = p.value(QStringLiteral("ratio"), 1.0).toDouble();
    s.angle = p.value(QStringLiteral("angle")).toDouble();
    s.rot90 = p.value(QStringLiteral("rot90")).toInt();
    s.flipH = p.value(QStringLiteral("flipH")).toBool();
    s.flipV = p.value(QStringLiteral("flipV")).toBool();
    return s;
}

CropRotateModel::Snapshot CropRotateOperation::fullFrame() {
    return {QRectF(0, 0, 1, 1), false, 1.0, 0.0, 0, false, false};
}

QString CropRotateOperation::title() const {
    return qtTrId("裁剪 / 旋转");
}

QString CropRotateOperation::titleFor(const QVariantMap& params) const {
    const auto s = fromParams(params);
    if (!isFullBox(s.box)) {
        CropRotateModel model(QSize(params.value(QStringLiteral("srcW")).toInt(),
                                    params.value(QStringLiteral("srcH")).toInt()));
        model.restore(s);
        return s.ratioLocked ? qtTrId("裁剪 %1").arg(model.ratioText()) : qtTrId("裁剪");
    }
    if (!qFuzzyIsNull(s.angle)) return qtTrId("旋转 / 拉直");
    if (s.rot90 != 0) return qtTrId("旋转");
    if (s.flipH || s.flipV) return qtTrId("翻转");
    return title();
}

QString CropRotateOperation::summarize(const QVariantMap& params) const {
    const auto s = fromParams(params);
    CropRotateModel model(QSize(params.value(QStringLiteral("srcW")).toInt(),
                                params.value(QStringLiteral("srcH")).toInt()));
    model.restore(s);
    QStringList parts;
    if (!isFullBox(s.box) && !model.imageSize().isEmpty()) {
        const QRect r = isPureCrop(s) ? pureCropRect(s.box, model.imageSize()) : model.cropRect();
        parts << qtTrId("%1 × %2 · 起点 (%3, %4)").arg(r.width()).arg(r.height()).arg(r.x()).arg(r.y());
    }
    if (!qFuzzyIsNull(s.angle)) parts << qtTrId("拉直 %1").arg(model.angleText());
    if (s.rot90 != 0) parts << qtTrId("顺时针 %1°").arg(s.rot90);
    if (s.flipH) parts << qtTrId("水平翻转");
    if (s.flipV) parts << qtTrId("垂直翻转");
    return parts.join(QStringLiteral(" · "));
}

QVariantMap CropRotateOperation::upgrade(const QVariantMap& params, int fromVersion) const {
    return fromVersion == version() ? params : QVariantMap{};
}

QImage CropRotateOperation::apply(const QImage& input, const QVariantMap& params,
                                  const std::atomic_bool*) const {
    if (input.isNull()) return {};
    const auto s = fromParams(params);
    if (isPureCrop(s)) return isFullBox(s.box) ? input : crop(input, pureCropRect(s.box, input.size()));
    CropRotateModel model(input.size());
    model.restore(s);
    return model.compose(input);
}

void CropRotateOperation::edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                               std::function<void(const QVariantMap&)> accepted) const {
    CropRotateDialog dlg(input, parent);
    dlg.setInitialState(fromParams(params));
    if (dlg.exec() == QDialog::Accepted && accepted) accepted(toParams(dlg.model()->snapshot(), input.size()));
}

}  // namespace geometry
