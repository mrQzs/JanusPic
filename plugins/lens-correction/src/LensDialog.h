#pragma once

#include "LensOperation.h"

#include <QDialog>
#include <QImage>
#include <QVariantMap>

class QComboBox;
class QLabel;
class QSlider;

namespace janus::uikit {
class CompareSegment;
class EditNote;
class EditSegment;
class StageTag;
}

namespace lens {

// 设计稿 B7-T6「镜头校正」:左侧预览(原图 / 对比 / 结果,结果上叠检查直线用的网格),
// 右侧识别结果、镜头选择,以及畸变 / 暗角 / 色差三个开关。没匹配上时只能校正暗角(带强度)。
class LensDialog final : public QDialog {
    Q_OBJECT
public:
    LensDialog(const QImage& source, const ShotInfo& shot, QWidget* parent = nullptr);

    QVariantMap params() const;
    void setInitialState(const QVariantMap& params);   // B7-T4「调整…」

private:
    void selectLens(const Lens* lens, bool manual);
    void refresh();
    void updatePreview();

    QImage m_source;
    QImage m_previewBase;
    ShotInfo m_shot;
    double m_crop = 1.0;
    const Camera* m_camera = nullptr;
    const Lens* m_autoLens = nullptr;
    const Lens* m_lens = nullptr;
    bool m_manual = false;
    QVector<const Lens*> m_choices;   // 下拉框第 1 项起对应的镜头

    QLabel* m_preview = nullptr;
    janus::uikit::CompareSegment* m_compare = nullptr;
    janus::uikit::StageTag* m_tag = nullptr;
    janus::uikit::EditNote* m_match = nullptr;
    QComboBox* m_lensBox = nullptr;
    janus::uikit::EditSegment* m_distortion = nullptr;
    janus::uikit::EditSegment* m_vignetting = nullptr;
    janus::uikit::EditSegment* m_tca = nullptr;
    QWidget* m_amountRow = nullptr;
    QSlider* m_amount = nullptr;
    QLabel* m_amountValue = nullptr;
};

}  // namespace lens
