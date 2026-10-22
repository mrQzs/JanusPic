#pragma once

#include <QWidget>

#include <functional>

namespace janus::ui {

// 工具栏上的 5 颗评分星(设计稿 B2-01 整理与选片):实心为已评、空心为未评,悬停预览;
// 单击设星,单击当前星即清除(与对比选片窗同语义);左右方向键 ±1。实际写入由
// onRate 回调交给主窗口(CullStore)。
class RatingStars final : public QWidget {
public:
    explicit RatingStars(QWidget* parent = nullptr);

    void setRating(int rating);            // 0–5
    int  rating() const { return m_rating; }
    void setColors(const QColor& filled, const QColor& empty);
    void setOnRate(std::function<void(int)> onRate) { m_onRate = std::move(onRate); }
    QRect starRect(int star) const;        // 1–5(测试与命中用)

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    int  starAt(const QPoint& pos) const;
    void request(int rating);
    void syncAccessibleName();

    int    m_rating = 0;
    int    m_hover = 0;
    QColor m_filled{0x00, 0x72, 0xa8};
    QColor m_empty{0x62, 0x68, 0x76};
    std::function<void(int)> m_onRate;
};

}  // namespace janus::ui
