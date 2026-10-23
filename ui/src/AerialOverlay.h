#pragma once

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QSize>
#include <QWidget>

class QMouseEvent;
class QPaintEvent;

namespace janus::ui {

// 鸟瞰图浮层：半透明小窗，画全图缩略 + 当前可见视口矩形，点击/拖动发 centerRequested。
// 自身只做几何与绘制，不感知主视图；ImageView 负责显隐和坐标互转。
// B3-02:画布浮层深底卡片(6px 内距、10 圆角),可视框用浮层强调色,底行写当前缩放;
// 设计稿底行左侧的「Ctrl+B」不放(规则 6)。
class AerialOverlay final : public QWidget {
    Q_OBJECT
public:
    explicit AerialOverlay(QWidget* parent = nullptr);

    // 设置缩略图 + 全图原始尺寸；自动 resize 到 preview 加内距与底行。
    // preview 为空 / imageSize 为空 → 重置为不可绘制状态。
    void setImageData(const QImage& preview, QSize imageSize);

    // 当前可见区（image 坐标系），驱动重画。
    void setVisibleRectInImage(const QRectF& rectInImage);

    // 把 overlay 局部坐标线性映射回 image 坐标（无图时返回 (0,0)）。
    QPointF overlayToImage(QPoint local) const;

    void setAccent(const QColor& accent);     // 可视框颜色(overlay.accent,随主题)
    void setZoomPercent(double pct);          // 底行读数
    void setFooterText(const QString& text);  // 非空时底行改写它(长图写位置百分比)
    void setStripMode(bool strip);            // B8-05 长图竖条:底行居中、小字

    QSize imageSize() const noexcept { return m_imageSize; }
    static constexpr int kPad = 6;
    bool  hasPreview() const noexcept { return !m_preview.isNull() && !m_imageSize.isEmpty(); }

signals:
    void centerRequested(QPointF imagePos);

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    int footerHeight() const;
    void relayout();

    QColor m_accent{0x52, 0xE4, 0xFC};
    QString m_zoomText;
    QString m_footerText;
    bool m_strip = false;
    QImage m_preview;
    QSize  m_imageSize;
    QRectF m_visibleInImage;
};

}  // namespace janus::ui
