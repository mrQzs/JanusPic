#pragma once

#include <QWidget>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>

class QImage;
class QRect;

namespace janus::ui {

// 看图态只读 RGB 直方图。与 color-adjust 插件 color_adjust::computeHistogram 有意分离
// （插件版=编辑态分通道实时预览，含 luma，绑定 color-adjust 管线）；不触碰插件。
struct RgbHistogram {
    std::array<quint32, 256> r{};
    std::array<quint32, 256> g{};
    std::array<quint32, 256> b{};
    quint32 total = 0;                 // 计入像素数（= w·h）
    quint32 peak() const noexcept;     // R/G/B 全 bin 最大计数；空图 0
};

// 统计 RGB 直方图；空图返回全零。忽略 alpha（按像素 RGB 值计）。
RgbHistogram computeRgbHistogram(const QImage& src);

// 按原图逐块(每边 ≤512,与 IImagePyramid / ExactImageBacking 的区域读取上限一致)
// 统计,内存只占一块。readRegion 读不出(空图)或 cancel 置位时返回空。
// progress 收 0..100,只在百分比变化时调用;都在调用线程上执行。
std::optional<RgbHistogram> computeRgbHistogramTiled(
    QSize fullSize,
    const std::function<QImage(const QRect&, const std::atomic_bool*)>& readRegion,
    const std::atomic_bool* cancel,
    const std::function<void(int)>& progress);

// 只读 RGB 直方图显示控件。setImage 重算并重绘。
class HistogramView : public QWidget {
    Q_OBJECT
public:
    explicit HistogramView(QWidget* parent = nullptr);
    void setImage(const QImage& img);
    void setHistogram(const RgbHistogram& hist);
    const RgbHistogram& histogram() const noexcept { return m_hist; }
    QSize sizeHint() const override { return QSize(220, 96); }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    RgbHistogram m_hist;
};

}  // namespace janus::ui
