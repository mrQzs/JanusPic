#pragma once

#include <QString>
#include <QWidget>

class QLabel;

namespace janus::ui {

// 品牌徽标:双面渐变 logo + 字标「Janus·Pic」,对齐设计稿 .brand。
// 放在菜单栏左角。自适应:logo 边长按字高派生、随 DPI/字号缩放,不写死像素。
// 品牌色(青→品红,“一体两面”)为固定品牌标识,不随明暗主题变化。
class BrandBadge final : public QWidget {
    Q_OBJECT
public:
    explicit BrandBadge(QWidget* parent = nullptr);

    QString wordmark() const;            // 完整字标文本 "JanusPic"(测试/无障碍用)
    int     logoSide() const;            // 当前 logo 边长(像素),验证随字体自适应

protected:
    void changeEvent(QEvent* e) override;   // 字体变化时重算 logo 尺寸

private:
    void relayoutLogo();

    QLabel* m_logo  = nullptr;
    QLabel* m_janus = nullptr;
    QLabel* m_pic   = nullptr;
};

}  // namespace janus::ui
