#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>
#include <QWidget>

class QLabel;

namespace janus::ui {

// 品牌徽标(B2-12 标题栏左端):中性圆底 + 扁平 Logo,随后字标「JanusPic」
// 与次要字「双鉴」。扁平 Logo 的同色瓣在品牌色金属栏上只有 1.4–1.9:1,
// 必须垫中性圆底(绿白白底、红黑近黑底,外加 1px 细圈),圆底色由主窗口
// 按主题经 setBadgeColors 下发;字色走全局 QSS(bar.ink / bar.ink2)。
// 自适应:圆底边长按字高派生、随 DPI/字号缩放,不写死像素。
class BrandBadge final : public QWidget {
    Q_OBJECT
public:
    explicit BrandBadge(QWidget* parent = nullptr);

    QString wordmark() const;            // 字标文本 "JanusPic"(测试/无障碍用)
    QString subtitle() const;            // 次要字「双鉴」
    int     logoSide() const;            // 当前徽标边长(像素),验证随字体自适应
    QPixmap logoPixmap() const;          // 当前徽标位图(测试用,非空即已加载品牌图)

    void   setBadgeColors(const QColor& disc, const QColor& ring);
    QColor discColor() const { return m_disc; }

protected:
    void changeEvent(QEvent* e) override;   // 字体变化时重算徽标尺寸
    bool event(QEvent* e) override;         // DevicePixelRatioChange 重渲徽标(F16/P58)

private:
    void relayoutLogo();

    QPixmap m_logoSource;                // 品牌图源(512px),缩放时不反复解码资源
    QColor  m_disc = Qt::white;          // 中性圆底
    QColor  m_ring = QColor(0x06, 0x22, 0x2B, 46);   // 1px 细圈(绿白默认)
    QLabel* m_logo  = nullptr;
    QLabel* m_janus = nullptr;
    QLabel* m_sub   = nullptr;
};

}  // namespace janus::ui
