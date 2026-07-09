#pragma once

#include <QPixmap>
#include <QString>
#include <QWidget>

class QLabel;

namespace janus::ui {

// 品牌徽标:品牌 logo 图片 + 字标「Janus·Pic」,对齐设计稿 .brand。
// logo 为透明底品牌图(:/janus/brand/logo.png,青品双色环 + 双面人头,
// 「一体两面」),为固定品牌标识,不随明暗主题变化。
// 放在菜单栏左角。自适应:logo 边长按字高派生、随 DPI/字号缩放,不写死像素。
class BrandBadge final : public QWidget {
    Q_OBJECT
public:
    explicit BrandBadge(QWidget* parent = nullptr);

    QString wordmark() const;            // 完整字标文本 "JanusPic"(测试/无障碍用)
    int     logoSide() const;            // 当前 logo 边长(像素),验证随字体自适应
    QPixmap logoPixmap() const;          // 当前 logo 位图(测试用,非空即已加载品牌图)

protected:
    void changeEvent(QEvent* e) override;   // 字体变化时重算 logo 尺寸
    bool event(QEvent* e) override;         // DevicePixelRatioChange 重渲 logo(F16/P58)

private:
    void relayoutLogo();

    QPixmap m_logoSource;                // 品牌图源(512px),缩放时不反复解码资源
    QLabel* m_logo  = nullptr;
    QLabel* m_janus = nullptr;
    QLabel* m_pic   = nullptr;
};

}  // namespace janus::ui
