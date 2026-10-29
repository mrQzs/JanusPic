#pragma once

#include <QDialog>
#include <QImage>
#include <QSize>

class QRadioButton;
class QVBoxLayout;

namespace upscale {

// 设计稿 B7-T2「处理前检查」:整张图直接放大会超出上限时先弹出,给两条可行的出路——
// 只处理框选的一块区域,或先缩小再放大;整张图那一行列出原因但不能选。
class UpscalePrecheckDialog final : public QDialog {
    Q_OBJECT
public:
    enum class Choice { Region, Downscale };

    UpscalePrecheckDialog(const QImage& source, int scale, QWidget* parent = nullptr);

    Choice choice() const;
    QSize downscaledSize() const { return m_downscaled; }

private:
    QWidget* addOption(QVBoxLayout* list, QRadioButton* radio, const QString& tag,
                       const QString& sub, bool feasible);

    QSize m_downscaled;
    QRadioButton* m_region = nullptr;
    QRadioButton* m_downscale = nullptr;
};

}  // namespace upscale
