#include <QCoreApplication>
#include "FrameOperation.h"

#include "FrameDialog.h"

#include <cmath>
#include <memory>

namespace frame {

namespace {
QString colorText(const QColor& c) { return c.name(QColor::HexArgb); }
}  // namespace

QVariantMap FrameOperation::toParams(const Spec& s, int widthStep, QSize input) {
    return {{QStringLiteral("left"), s.left}, {QStringLiteral("top"), s.top},
            {QStringLiteral("right"), s.right}, {QStringLiteral("bottom"), s.bottom},
            {QStringLiteral("fill"), int(s.fill)},
            {QStringLiteral("color"), colorText(s.color)}, {QStringLiteral("color2"), colorText(s.color2)},
            {QStringLiteral("caption"), s.caption}, {QStringLiteral("captionLine2"), s.captionLine2},
            {QStringLiteral("captionColor"), colorText(s.captionColor)},
            {QStringLiteral("look"), int(s.look)},
            {QStringLiteral("corner"), s.cornerRadius}, {QStringLiteral("shadow"), s.shadowStrength},
            {QStringLiteral("exifLayout"), int(s.exifLayout)},
            {QStringLiteral("widthStep"), widthStep},
            {QStringLiteral("srcMin"), qMin(input.width(), input.height())}};
}

Spec FrameOperation::specFor(const QVariantMap& p, QSize input) {
    Spec s;
    const int recorded = p.value(QStringLiteral("srcMin")).toInt();
    const int now = qMin(input.width(), input.height());
    const double k = recorded > 0 && now > 0 ? double(now) / recorded : 1.0;
    const auto side = [&](const char* key) {
        const int v = p.value(QLatin1String(key)).toInt();
        return v > 0 ? qMax(1, int(std::lround(v * k))) : 0;
    };
    s.left = side("left");
    s.top = side("top");
    s.right = side("right");
    s.bottom = side("bottom");
    s.fill = Fill(p.value(QStringLiteral("fill")).toInt());
    s.color = QColor(p.value(QStringLiteral("color"), QStringLiteral("#ffffffff")).toString());
    s.color2 = QColor(p.value(QStringLiteral("color2"), QStringLiteral("#ffc8c8c8")).toString());
    s.caption = p.value(QStringLiteral("caption")).toString();
    s.captionLine2 = p.value(QStringLiteral("captionLine2")).toString();
    s.captionColor = QColor(p.value(QStringLiteral("captionColor"), QStringLiteral("#ff3c3c3c")).toString());
    s.look = Look(p.value(QStringLiteral("look"), int(Look::Solid)).toInt());
    s.cornerRadius = p.value(QStringLiteral("corner")).toInt();
    s.shadowStrength = p.value(QStringLiteral("shadow")).toInt();
    s.exifLayout = ExifLayout(p.value(QStringLiteral("exifLayout")).toInt());
    return s;
}

QString FrameOperation::title() const {
    return qtTrId("添加边框");
}

QString FrameOperation::summarize(const QVariantMap& params) const {
    const int l = params.value(QStringLiteral("left")).toInt();
    const int t = params.value(QStringLiteral("top")).toInt();
    const int r = params.value(QStringLiteral("right")).toInt();
    const int b = params.value(QStringLiteral("bottom")).toInt();
    if (l == t && t == r && r == b) return qtTrId("四边各 %1 px").arg(l);
    if (l == t && t == r) return qtTrId("左右上各 %1 px，底边 %2 px").arg(l).arg(b);
    return qtTrId("左 %1 · 上 %2 · 右 %3 · 下 %4 px").arg(l).arg(t).arg(r).arg(b);
}

QVariantMap FrameOperation::upgrade(const QVariantMap& params, int fromVersion) const {
    return fromVersion == version() ? params : QVariantMap{};
}

QImage FrameOperation::apply(const QImage& input, const QVariantMap& params, const std::atomic_bool*) const {
    if (input.isNull()) return {};
    return frame::apply(input, specFor(params, input.size()));
}

void FrameOperation::edit(const QImage& input, const QVariantMap& params, QWidget* parent,
                          std::function<void(const QVariantMap&)> accepted) const {
    if (!m_factory) return;
    std::unique_ptr<FrameDialog> dlg(m_factory(input, parent));
    if (!dlg) return;
    dlg->setInitialState(specFor(params, input.size()), params.value(QStringLiteral("widthStep"), 6).toInt());
    if (dlg->exec() == QDialog::Accepted && accepted)
        accepted(toParams(dlg->spec(), dlg->widthStep(), input.size()));
}

}  // namespace frame
