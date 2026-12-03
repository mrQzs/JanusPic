#pragma once

#include "LensCorrection.h"
#include "janus/uikit/IEditOperation.h"

#include <functional>

class QWidget;

namespace lens {

class LensDialog;

// 拍摄信息:从 EXIF(RAW 走 LibRaw)读;读不到的焦距 / 光圈为 0,对焦距离默认无穷远。
struct ShotInfo {
    QString make, model, lens;
    double focal = 0, aperture = 0, distance = 1000;
};

// B7-T6:镜头校正记成一步可重调的操作。参数里存镜头库的型号键和拍摄参数,
// 重算时不再读 EXIF;没有镜头配置时只做通用暗角校正。
class LensOperation final : public janus::uikit::IEditOperation {
public:
    static constexpr const char* kId = "lens.correct";

    using DialogFactory = std::function<LensDialog*(const QImage& source, QWidget* parent)>;
    void setDialogFactory(DialogFactory factory) { m_factory = std::move(factory); }

    // 按参数找镜头、插值出校正参数,以及要用的开关。
    static Profile profileFor(const QVariantMap& params);
    static Settings settingsFor(const QVariantMap& params);

    QString id() const override { return QString::fromLatin1(kId); }
    int version() const override { return 1; }
    QString title() const override;
    QString summarize(const QVariantMap& params) const override;
    QVariantMap upgrade(const QVariantMap& params, int fromVersion) const override;
    QImage apply(const QImage& input, const QVariantMap& params,
                 const std::atomic_bool* cancel) const override;
    void edit(const QImage& input, const QVariantMap& params, QWidget* parent,
              std::function<void(const QVariantMap&)> accepted) const override;

private:
    DialogFactory m_factory;
};

}  // namespace lens
